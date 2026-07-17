/*++

Copyright (c) Microsoft Corporation.  All rights reserved.

    THIS CODE AND INFORMATION IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY
    KIND, EITHER EXPRESSED OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
    IMPLIED WARRANTIES OF MERCHANTABILITY AND/OR FITNESS FOR A PARTICULAR
    PURPOSE.

Module Name:

    Toaster.c

Abstract:

    This is a simple form of function driver for toaster device. The driver
    doesn't handle any PnP and Power events because the framework provides
    default behavior for those events. This driver has enough support to
    allow an user application (toast/notify.exe) to open the device
    interface registered by the driver and send read, write or ioctl requests.

    [Training answer version] This file contains the model answers for
    exercises 1-5 of the learning material in _learning\toaster.
    Exercise sections are marked with [Ex.N].

Environment:

    Kernel mode

--*/

#include "toaster.h"

#ifdef ALLOC_PRAGMA
#pragma alloc_text (INIT, DriverEntry)
#pragma alloc_text (PAGE, ToasterEvtDeviceAdd)
#pragma alloc_text (PAGE, ToasterEvtIoRead)
#pragma alloc_text (PAGE, ToasterEvtIoWrite)
#pragma alloc_text (PAGE, ToasterEvtIoDeviceControl)
//
// [Ex.5] PrepareHardware/ReleaseHardware are called at PASSIVE_LEVEL only,
// so they can be made pageable. D0Entry/D0Exit are intentionally NOT in the
// PAGE section: they are on the power-up/down path and must stay resident.
//
#pragma alloc_text (PAGE, ToasterEvtDevicePrepareHardware)
#pragma alloc_text (PAGE, ToasterEvtDeviceReleaseHardware)
#endif


NTSTATUS
DriverEntry(
    IN PDRIVER_OBJECT  DriverObject,
    IN PUNICODE_STRING RegistryPath
    )
/*++

Routine Description:
    DriverEntry initializes the driver and is the first routine called by the
    system after the driver is loaded. DriverEntry configures and creates a WDF driver
    object.

Return Value:

    STATUS_SUCCESS if successful,
    STATUS_UNSUCCESSFUL otherwise.

--*/
{
    NTSTATUS            status = STATUS_SUCCESS;
    WDF_DRIVER_CONFIG   config;

    KdPrint(("Toaster Function Driver Sample - Driver Framework Edition.\n"));

    //
    // Initialize driver config to control the attributes that
    // are global to the driver.
    //
    WDF_DRIVER_CONFIG_INIT(
        &config,
        ToasterEvtDeviceAdd
        );

    //
    // Create a framework driver object to represent our driver.
    //
    status = WdfDriverCreate(
        DriverObject,
        RegistryPath,
        WDF_NO_OBJECT_ATTRIBUTES, // Driver Attributes
        &config,          // Driver Config Info
        WDF_NO_HANDLE
        );

    if (!NT_SUCCESS(status)) {
        KdPrint( ("WdfDriverCreate failed with status 0x%x\n", status));
    }

    return status;
}


NTSTATUS
ToasterEvtDeviceAdd(
    IN WDFDRIVER       Driver,
    IN PWDFDEVICE_INIT DeviceInit
    )
/*++
Routine Description:

    ToasterEvtDeviceAdd is called by the framework in response to AddDevice
    call from the PnP manager. We create and initialize a WDF device object to
    represent a new instance of toaster device.

--*/
{
    NTSTATUS                     status = STATUS_SUCCESS;
    PFDO_DATA                    fdoData;
    WDF_IO_QUEUE_CONFIG          queueConfig;
    WDF_OBJECT_ATTRIBUTES        fdoAttributes;
    WDF_OBJECT_ATTRIBUTES        lockAttributes;
    WDF_PNPPOWER_EVENT_CALLBACKS pnpPowerCallbacks;
    WDFDEVICE                    hDevice;
    WDFQUEUE                     queue;

    UNREFERENCED_PARAMETER(Driver);

    PAGED_CODE();

    KdPrint(("ToasterEvtDeviceAdd called\n"));

    //
    // [Ex.5] Register PnP and Power callbacks. This MUST be done on the
    // DeviceInit structure BEFORE WdfDeviceCreate: once the device object
    // exists the framework has already fixed its PnP/power behavior, and
    // WdfDeviceCreate clears DeviceInit (ownership moves to the framework).
    //
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnpPowerCallbacks);

    pnpPowerCallbacks.EvtDevicePrepareHardware = ToasterEvtDevicePrepareHardware;
    pnpPowerCallbacks.EvtDeviceReleaseHardware = ToasterEvtDeviceReleaseHardware;
    pnpPowerCallbacks.EvtDeviceD0Entry = ToasterEvtDeviceD0Entry;
    pnpPowerCallbacks.EvtDeviceD0Exit = ToasterEvtDeviceD0Exit;

    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnpPowerCallbacks);

    //
    // Initialize attributes and a context area for the device object.
    //
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&fdoAttributes, FDO_DATA);

    //
    // Create a framework device object.This call will in turn create
    // a WDM device object, attach to the lower stack, and set the
    // appropriate flags and attributes.
    //
    status = WdfDeviceCreate(&DeviceInit, &fdoAttributes, &hDevice);
    if (!NT_SUCCESS(status)) {
        KdPrint( ("WdfDeviceCreate failed with status code 0x%x\n", status));
        return status;
    }

    //
    // Get the device context by using the accessor function specified in
    // the WDF_DECLARE_CONTEXT_TYPE_WITH_NAME macro for FDO_DATA.
    //
    fdoData = ToasterFdoGetData(hDevice);

    //
    // [Ex.2] Initialize the statistics counters. The context memory is
    // zero-initialized by the framework, but being explicit documents
    // the intent.
    //
    fdoData->ReadCount = 0;
    fdoData->WriteCount = 0;
    fdoData->LastWriteLength = 0;

    //
    // [Ex.3] Initialize the echo storage and create the wait lock that
    // serializes access to it. Parent the lock to the device so it is
    // deleted automatically when the device goes away.
    //
    fdoData->EchoLength = 0;

    WDF_OBJECT_ATTRIBUTES_INIT(&lockAttributes);
    lockAttributes.ParentObject = hDevice;

    status = WdfWaitLockCreate(&lockAttributes, &fdoData->EchoLock);
    if (!NT_SUCCESS(status)) {
        KdPrint( ("WdfWaitLockCreate failed 0x%x\n", status));
        return status;
    }

    //
    // Tell the Framework that this device will need an interface
    //
    status = WdfDeviceCreateDeviceInterface(
                 hDevice,
                 (LPGUID) &GUID_DEVINTERFACE_TOASTER,
                 NULL // ReferenceString
             );

    if (!NT_SUCCESS (status)) {
        KdPrint( ("WdfDeviceCreateDeviceInterface failed 0x%x\n", status));
        return status;
    }

    //
    // Register I/O callbacks to tell the framework that you are interested
    // in handling IRP_MJ_READ, IRP_MJ_WRITE, and IRP_MJ_DEVICE_CONTROL requests.
    // WdfIoQueueDispatchParallel means that we are capable of handling
    // all the I/O requests simultaneously and we are responsible for protecting
    // data that could be accessed by these callbacks simultaneously.
    //
    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueConfig,  WdfIoQueueDispatchParallel);

    queueConfig.EvtIoRead = ToasterEvtIoRead;
    queueConfig.EvtIoWrite = ToasterEvtIoWrite;
    queueConfig.EvtIoDeviceControl = ToasterEvtIoDeviceControl;

    //
    // See the original sample for the full explanation of why EvtIoStop is
    // not required for this driver (requests are completed in the handlers
    // and never held by the driver).
    //
    __analysis_assume(queueConfig.EvtIoStop != 0);
    status = WdfIoQueueCreate(
        hDevice,
        &queueConfig,
        WDF_NO_OBJECT_ATTRIBUTES,
        &queue
        );
    __analysis_assume(queueConfig.EvtIoStop == 0);

    if (!NT_SUCCESS (status)) {

        KdPrint( ("WdfIoQueueCreate failed 0x%x\n", status));
        return status;
    }

    //
    // [Ex.1] Log successful completion of the device initialization.
    //
    KdPrint(("ToasterEvtDeviceAdd: device initialized successfully\n"));

    return status;
}

VOID
ToasterEvtIoRead (
    WDFQUEUE      Queue,
    WDFREQUEST    Request,
    size_t        Length
    )
/*++

Routine Description:

    Performs read from the toaster device. This event is called when the
    framework receives IRP_MJ_READ requests.

    [Ex.3] Returns the data most recently written to the device (echo).

--*/
{
    NTSTATUS    status;
    ULONG_PTR   bytesCopied = 0;
    WDFMEMORY   memory;
    WDFDEVICE   device;
    PFDO_DATA   fdoData;
    size_t      bytesToCopy;

    PAGED_CODE();

    //
    // [Ex.2] The EvtIo callbacks receive the queue, not the device, so
    // walk up: queue -> device -> context.
    //
    device = WdfIoQueueGetDevice(Queue);
    fdoData = ToasterFdoGetData(device);

    //
    // [Ex.2] The queue is parallel, so this callback can run concurrently
    // on several threads. Use an interlocked operation for the counter.
    //
    InterlockedIncrement(&fdoData->ReadCount);

    //
    // [Ex.1] Log the requested length as well.
    //
    KdPrint(( "ToasterEvtIoRead: Request: 0x%p, Length: %Iu, ReadCount: %d\n",
                                    Request, Length, fdoData->ReadCount));

    //
    // Get the request memory and perform the read operation.
    // For a read, the application receives data, so from the driver's
    // point of view this is the OUTPUT buffer.
    //
    status = WdfRequestRetrieveOutputMemory(Request, &memory);
    if(NT_SUCCESS(status) ) {
        //
        // [Ex.3] Copy the stored echo data back to the application.
        // Only the smaller of (stored length, requested length) is copied.
        // WdfMemoryCopyFromBuffer validates the destination size for us.
        //
        WdfWaitLockAcquire(fdoData->EchoLock, NULL);

        bytesToCopy = min(fdoData->EchoLength, Length);

        if (bytesToCopy > 0) {
            status = WdfMemoryCopyFromBuffer(memory,
                                             0,             // DestinationOffset
                                             fdoData->EchoBuffer,
                                             bytesToCopy);
            if (NT_SUCCESS(status)) {
                bytesCopied = bytesToCopy;
            }
        }

        WdfWaitLockRelease(fdoData->EchoLock);
    }

    WdfRequestCompleteWithInformation(Request, status, bytesCopied);
}

VOID
ToasterEvtIoWrite (
    WDFQUEUE      Queue,
    WDFREQUEST    Request,
    size_t        Length
    )
/*++

Routine Description:

    Performs write to the toaster device. This event is called when the
    framework receives IRP_MJ_WRITE requests.

    [Ex.3] Stores the written data in the device context (echo).

--*/

{
    NTSTATUS    status;
    ULONG_PTR   bytesWritten = 0;
    WDFMEMORY   memory;
    WDFDEVICE   device;
    PFDO_DATA   fdoData;

    PAGED_CODE();

    device = WdfIoQueueGetDevice(Queue);
    fdoData = ToasterFdoGetData(device);

    //
    // [Ex.2] Count this write.
    //
    InterlockedIncrement(&fdoData->WriteCount);

    //
    // [Ex.1] Log the requested length as well.
    //
    KdPrint(("ToasterEvtIoWrite. Request: 0x%p, Length: %Iu, WriteCount: %d\n",
                                Request, Length, fdoData->WriteCount));

    //
    // [Ex.3] Reject writes that do not fit into the echo buffer. Check the
    // size BEFORE copying anything so the stored data is left untouched.
    //
    if (Length > sizeof(fdoData->EchoBuffer)) {
        WdfRequestCompleteWithInformation(Request,
                                          STATUS_INVALID_BUFFER_SIZE,
                                          0);
        return;
    }

    //
    // For a write, the application supplies data, so from the driver's
    // point of view this is the INPUT buffer.
    //
    status = WdfRequestRetrieveInputMemory(Request, &memory);
    if(NT_SUCCESS(status) ) {
        //
        // [Ex.3] Copy the application's data into our echo buffer.
        // WdfMemoryCopyToBuffer validates the source size for us.
        //
        WdfWaitLockAcquire(fdoData->EchoLock, NULL);

        status = WdfMemoryCopyToBuffer(memory,
                                       0,                   // SourceOffset
                                       fdoData->EchoBuffer,
                                       Length);
        if (NT_SUCCESS(status)) {
            fdoData->EchoLength = Length;

            //
            // [Ex.2] Remember the size of the last successful write.
            // Updated under the lock together with the echo data.
            //
            fdoData->LastWriteLength = (LONG) Length;

            bytesWritten = Length;
        }

        WdfWaitLockRelease(fdoData->EchoLock);
    }

    WdfRequestCompleteWithInformation(Request, status, bytesWritten);

}


VOID
ToasterEvtIoDeviceControl(
    IN WDFQUEUE     Queue,
    IN WDFREQUEST   Request,
    IN size_t       OutputBufferLength,
    IN size_t       InputBufferLength,
    IN ULONG        IoControlCode
    )
/*++
Routine Description:

    This event is called when the framework receives IRP_MJ_DEVICE_CONTROL
    requests from the system.

    [Ex.4] Implements IOCTL_TOASTER_GET_STATS.

--*/
{
    NTSTATUS  status = STATUS_SUCCESS;
    ULONG_PTR info = 0;
    WDFDEVICE device;
    PFDO_DATA fdoData;

    UNREFERENCED_PARAMETER(OutputBufferLength);
    UNREFERENCED_PARAMETER(InputBufferLength);

    PAGED_CODE();

    device = WdfIoQueueGetDevice(Queue);
    fdoData = ToasterFdoGetData(device);

    //
    // [Ex.1] Log which control code arrived and the buffer sizes.
    //
    KdPrint(("ToasterEvtIoDeviceControl: IoControlCode: 0x%x, InLen: %Iu, OutLen: %Iu\n",
                IoControlCode, InputBufferLength, OutputBufferLength));

    switch (IoControlCode) {

    //
    // [Ex.4] Return the I/O statistics to the caller.
    //
    case IOCTL_TOASTER_GET_STATS:
    {
        PTOASTER_STATS stats;

        //
        // Passing sizeof(TOASTER_STATS) as the minimum size makes the
        // framework fail the call with STATUS_BUFFER_TOO_SMALL if the
        // application's output buffer cannot hold the structure.
        //
        status = WdfRequestRetrieveOutputBuffer(Request,
                                                sizeof(TOASTER_STATS),
                                                &stats,
                                                NULL);
        if (!NT_SUCCESS(status)) {
            break;
        }

        stats->ReadCount = (ULONG) fdoData->ReadCount;
        stats->WriteCount = (ULONG) fdoData->WriteCount;
        stats->LastWriteLength = (ULONG) fdoData->LastWriteLength;

        //
        // Report how many bytes we are returning; this becomes the
        // application's lpBytesReturned.
        //
        info = sizeof(TOASTER_STATS);
        break;
    }

    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
    }

    //
    // Complete the Request.
    //
    WdfRequestCompleteWithInformation(Request, status, info);
}


NTSTATUS
ToasterEvtDevicePrepareHardware(
    WDFDEVICE      Device,
    WDFCMRESLIST   ResourcesRaw,
    WDFCMRESLIST   ResourcesTranslated
    )
/*++

Routine Description:

    [Ex.5] Called when the PnP manager starts the device
    (IRP_MN_START_DEVICE). A driver for real hardware would map its
    hardware resources (registers, ports) here; the toaster has none.

--*/
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(ResourcesRaw);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    PAGED_CODE();

    KdPrint(("ToasterEvtDevicePrepareHardware called\n"));

    return STATUS_SUCCESS;
}

NTSTATUS
ToasterEvtDeviceReleaseHardware(
    IN WDFDEVICE    Device,
    IN WDFCMRESLIST ResourcesTranslated
    )
/*++

Routine Description:

    [Ex.5] Called when the PnP manager revokes the hardware resources
    (IRP_MN_STOP_DEVICE / IRP_MN_REMOVE_DEVICE). A driver for real
    hardware would unmap here whatever PrepareHardware mapped.

--*/
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(ResourcesTranslated);

    PAGED_CODE();

    KdPrint(("ToasterEvtDeviceReleaseHardware called\n"));

    return STATUS_SUCCESS;
}

NTSTATUS
ToasterEvtDeviceD0Entry(
    IN WDFDEVICE              Device,
    IN WDF_POWER_DEVICE_STATE PreviousState
    )
/*++

Routine Description:

    [Ex.5] Called every time the device enters the working power state
    (D0): after start, on resume from sleep, etc. Do NOT make this
    routine pageable.

--*/
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(PreviousState);

    KdPrint(("ToasterEvtDeviceD0Entry: PreviousState: %d\n", PreviousState));

    return STATUS_SUCCESS;
}

NTSTATUS
ToasterEvtDeviceD0Exit(
    IN WDFDEVICE              Device,
    IN WDF_POWER_DEVICE_STATE TargetState
    )
/*++

Routine Description:

    [Ex.5] Called every time the device leaves the working power state
    (D0): on sleep, disable, removal, shutdown. Do NOT make this routine
    pageable.

--*/
{
    UNREFERENCED_PARAMETER(Device);
    UNREFERENCED_PARAMETER(TargetState);

    KdPrint(("ToasterEvtDeviceD0Exit: TargetState: %d\n", TargetState));

    return STATUS_SUCCESS;
}
