# 02. toaster.c 全行解説

対象: [general/toaster/toastDrv/kmdf/func/simple/toaster.c](../../general/toaster/toastDrv/kmdf/func/simple/toaster.c)

このファイルは 4 つの関数 + おまじない部分だけでできています。
**必ず実物のコードをエディタで開いて、突き合わせながら**読んでください。

| 関数 | 役割 | 呼ばれるタイミング |
|---|---|---|
| `DriverEntry` | ドライバーの main 関数 | ドライバーが**メモリにロードされた直後**（1 回だけ） |
| `ToasterEvtDeviceAdd` | デバイスの初期化 | 担当**デバイスが見つかるたび**（デバイス毎に 1 回） |
| `ToasterEvtIoRead` | 読み取り処理 | アプリが `ReadFile` するたび |
| `ToasterEvtIoWrite` | 書き込み処理 | アプリが `WriteFile` するたび |
| `ToasterEvtIoDeviceControl` | IOCTL 処理 | アプリが `DeviceIoControl` するたび |

## 全体の時系列

```mermaid
sequenceDiagram
    participant OS as PnP マネージャー
    participant KMDF as KMDF フレームワーク
    participant Drv as toaster.c
    participant App as toast.exe

    Note over OS: デバイス発見・INF マッチ・ドライバーロード
    OS->>Drv: DriverEntry()
    Drv->>KMDF: WdfDriverCreate(EvtDeviceAdd を登録)
    OS->>KMDF: AddDevice（デバイス見つけた）
    KMDF->>Drv: ToasterEvtDeviceAdd()
    Drv->>KMDF: WdfDeviceCreate / インターフェース登録 / キュー作成
    Note over KMDF: PnP 開始・電源 ON 処理は<br>フレームワークが既定動作で実施
    App->>KMDF: CreateFile
    KMDF-->>App: 成功（既定動作: 常に成功させる）
    App->>KMDF: ReadFile
    KMDF->>Drv: ToasterEvtIoRead()
    Drv->>KMDF: WdfRequestCompleteWithInformation()
    KMDF-->>App: ReadFile が返る
    Note over OS: デバイス取り外し・削除も<br>フレームワークが既定動作で処理
```

---

## 1. ファイル冒頭（1〜36 行目）

### ヘッダーコメント（1〜26 行目）

Microsoft のドライバーサンプル共通の様式です。`Abstract:` に本質が書いてあります:

> This is a simple form of function driver for toaster device. The driver
> doesn't handle any PnP and Power events because the framework provides
> default behavior for those events.

「**PnP と電源イベントは一切処理しない。フレームワークの既定動作に任せる**」——
この 1 文がこのサンプルの設計方針そのものです。

### `#include "toaster.h"`（28 行目）

唯一の include。実体は隣の `..\shared\toaster.h`（featured 版と共用）で、
そこから `<ntddk.h>`（カーネル API）、`<wdf.h>`（KMDF）、`public.h`（GUID 定義）が
連鎖的に取り込まれます。詳細は 03 章。

### `#pragma alloc_text`（30〜36 行目）

```c
#ifdef ALLOC_PRAGMA
#pragma alloc_text (INIT, DriverEntry)
#pragma alloc_text (PAGE, ToasterEvtDeviceAdd)
...
#endif
```

関数を実行イメージのどのセクションに配置するかの指示です:

- **INIT セクション**: 初期化専用。`DriverEntry` は 1 回しか呼ばれないので、
  実行後に **OS がメモリから破棄してよい**領域に置く（メモリ節約）
- **PAGE セクション**: ページアウト可能な領域。使われていない間は
  物理メモリから追い出せる。**PASSIVE_LEVEL でしか実行できない**（01 章参照）

つまり「この 5 関数は全部 PASSIVE_LEVEL でしか呼ばれない前提です」という宣言でもあります。
だから各関数の先頭に `PAGED_CODE();`（前提の検証マクロ）が置かれています。

> 💡 現代の KMDF ドライバーではメモリ節約効果が小さいため省略されることも多いですが、
> サンプルや既存コードには頻出するので読めるようにしておきましょう。

---

## 2. DriverEntry（39〜106 行目）

```c
NTSTATUS
DriverEntry(
    IN PDRIVER_OBJECT  DriverObject,
    IN PUNICODE_STRING RegistryPath
    )
```

### 役割

ドライバーの「main 関数」。OS がドライバーを**メモリにロードした直後に 1 回だけ**呼びます。
この時点では**デバイスはまだ 1 台も存在しません**。ロードされただけです。

### 引数

- `DriverObject` — OS が確保した「このドライバー」を表す WDM の生オブジェクト。
  WDM 時代はこれに関数ポインタを大量に設定したが、KMDF ではそのまま `WdfDriverCreate` に渡すだけ
- `RegistryPath` — このドライバー用のレジストリパス
  （`HKLM\SYSTEM\CurrentControlSet\Services\wdfsimple`）。設定の保存場所に使える
- `IN` は「入力引数」を示す注釈マクロ（コンパイル結果には影響しない古い記法。
  現代は `_In_` という SAL 注釈を使う）

### 中身はたった 2 ステップ

```c
WDF_DRIVER_CONFIG_INIT(&config, ToasterEvtDeviceAdd);
```

`WDF_DRIVER_CONFIG` 構造体を初期化し、**EvtDeviceAdd コールバックを登録**します。
KMDF ではこの「`WDF_XXX_INIT` マクロで構造体を初期化 → Create 関数に渡す」という
パターンが何度も出てきます。必ず INIT マクロを使うのが作法です
（構造体サイズの設定などを正しくやってくれる）。

```c
status = WdfDriverCreate(
    DriverObject,             // OS から渡された生オブジェクト
    RegistryPath,
    WDF_NO_OBJECT_ATTRIBUTES, // 属性指定なし（既定でよい）
    &config,                  // ↑で作った設定
    WDF_NO_HANDLE             // 作られた WDFDRIVER ハンドルは受け取らない
    );
```

WDM の `DriverObject` を包む **WDFDRIVER オブジェクト**を作ります。
これで「以後の IRP はまず KMDF が受け取る」体制になります。

- `WDF_NO_OBJECT_ATTRIBUTES` / `WDF_NO_HANDLE` は「NULL でよい」を意味する読みやすさ用マクロ
- 戻り値チェック `if (!NT_SUCCESS(status))` — カーネルコードの鉄則。
  **すべての NTSTATUS 戻り値を必ず検査する**

> 💡 **ここで何をしていないか**にも注目。デバイス作成もインターフェース登録も何もしていません。
> DriverEntry は「デバイスが来たら `ToasterEvtDeviceAdd` を呼んでね」と予約するだけです。

---

## 3. ToasterEvtDeviceAdd（109〜235 行目）— このファイルの心臓部

```c
NTSTATUS
ToasterEvtDeviceAdd(
    IN WDFDRIVER       Driver,
    IN PWDFDEVICE_INIT DeviceInit
    )
```

### 役割

PnP マネージャーが「このドライバーが担当すべきデバイスを見つけた」ときに、
フレームワーク経由で呼ばれます。**デバイス 1 台につき 1 回**。
仕事は「WDFDEVICE（= FDO）を作って構成する」ことです。

### 引数

- `Driver` — DriverEntry で作られた WDFDRIVER（このサンプルでは未使用 →
  `UNREFERENCED_PARAMETER(Driver);` で「未使用警告」を抑止）
- `DeviceInit` — これから作るデバイスの「設計図」。フレームワークが確保して渡してくる。
  デバイス作成**前**の設定（PnP コールバック登録など）はこれに対して行う

先頭の `PAGED_CODE();` は前述のとおり「PASSIVE_LEVEL のはず」の表明です。

### ステップ 1: コンテキスト付き属性の準備（150 行目）

```c
WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&fdoAttributes, FDO_DATA);
```

「これから作るデバイスオブジェクトに **`FDO_DATA` 型のコンテキスト領域**を付けてほしい」
という属性設定です。`FDO_DATA` の定義は `shared/toaster.h` にあります（03 章参照）。
simple 版はコンテキストを実際にはほとんど使いませんが、
**演習 2 以降でここにメンバーを追加してデータを保存**します。

### ステップ 2: デバイス作成（157 行目）

```c
status = WdfDeviceCreate(&DeviceInit, &fdoAttributes, &hDevice);
```

ここで FDO が実際に作られ、デバイススタックに接続されます。1 行の裏でフレームワークが
WDM デバイスオブジェクト作成・下位スタックへのアタッチ・各種フラグ設定まで済ませます。

> ⚠ 第 1 引数が `&DeviceInit`（**ポインタのポインタ**）である点に注意。
> 成功すると `DeviceInit` の所有権はフレームワークに移り、変数は NULL にクリアされます。
> 「Create 後に DeviceInit を触ってはいけない」ことを API の形で強制する設計です。

### ステップ 3: コンテキストの取得（167 行目）

```c
fdoData = ToasterFdoGetData(hDevice);
```

ハンドルからコンテキスト領域のポインタを取り出します。`ToasterFdoGetData` は
ヘッダーの `WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(FDO_DATA, ToasterFdoGetData)` が
自動生成したアクセサ関数です。
（実は simple 版ではこの直後に何も書き込んでいないので取得だけして未使用です。
コンパイラに怒られないのは、取得した値を status 判定等に使わないだけで代入はしているから。）

### ステップ 4: デバイスインターフェース登録（172〜181 行目）

```c
status = WdfDeviceCreateDeviceInterface(
             hDevice,
             (LPGUID) &GUID_DEVINTERFACE_TOASTER,
             NULL // ReferenceString
         );
```

01 章 6 節で説明した「アプリがデバイスを見つけるための GUID 登録」です。
これにより OS がシンボリックリンクを生成し、`toast.exe` が
`SetupDi` API でパスを取得 → `CreateFile` できるようになります。

- `GUID_DEVINTERFACE_TOASTER` は `inc\public.h` で定義（`{781EF630-...}`）
- `ReferenceString` は 1 デバイスに複数の「窓口」を作るときの識別子。通常 NULL

### ステップ 5: I/O キューの作成（196〜232 行目）

```c
WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&queueConfig, WdfIoQueueDispatchParallel);

queueConfig.EvtIoRead = ToasterEvtIoRead;
queueConfig.EvtIoWrite = ToasterEvtIoWrite;
queueConfig.EvtIoDeviceControl = ToasterEvtIoDeviceControl;
```

- **デフォルトキュー** = 明示的に振り分け設定していない全要求が入る受け皿
- **`WdfIoQueueDispatchParallel`** = 複数の要求を同時にコールバックへ渡す方式。
  コメントにある通り「同時アクセスされるデータの保護はドライバーの責任」（→演習 3 で体験）
- Read / Write / DeviceControl の 3 種にハンドラーを登録。
  登録しなかった種類の要求は `EvtIoDefault`（未登録なら `STATUS_INVALID_DEVICE_REQUEST` で失敗）

```c
__analysis_assume(queueConfig.EvtIoStop != 0);
status = WdfIoQueueCreate(hDevice, &queueConfig, WDF_NO_OBJECT_ATTRIBUTES, &queue);
__analysis_assume(queueConfig.EvtIoStop == 0);
```

`WdfIoQueueCreate` でキューが実際に作られます。前後の `__analysis_assume` は
**実行コードではなく、静的解析ツール（SDV = Static Driver Verifier）向けの注釈**です。

長いコメント（203〜218 行目）の要旨:

- 既定でキューは電源管理連動（power-managed）になる
- 電源管理キューには通常 `EvtIoStop` コールバック（スリープ前に要求を返却させる仕組み）が
  必要で、SDV は無いと警告する
- しかしこのドライバーは**要求をその場で完了させ、保持し続けない**ので `EvtIoStop` は不要
- そこで「EvtIoStop はある、と仮定せよ」と SDV にだけ伝えて警告を抑止している

「要求を長時間保持するドライバーには EvtIoStop が必要」という知識ごと覚えておくと良いです。

### 戻り値

`return status;`（成功なら `STATUS_SUCCESS`）。途中で失敗した場合も、
**作りかけの WDFDEVICE の後始末はフレームワークがやってくれる**
（EvtDeviceAdd が失敗を返すと、作成済みオブジェクトは自動破棄される）。
エラーパスに `goto cleanup` の山が無いのは KMDF のおかげです。

---

## 4. ToasterEvtIoRead（237〜291 行目）

```c
VOID
ToasterEvtIoRead (
    WDFQUEUE      Queue,
    WDFREQUEST    Request,
    size_t        Length
    )
```

### 呼ばれ方

アプリが `ReadFile(handle, buffer, 10, ...)` すると、
`IRP_MJ_READ` → デフォルトキュー → このコールバック、と届きます。

- `Request` — この読み取り要求そのもの（WDFREQUEST）
- `Length` — アプリが要求したバイト数（例では 10）
- コメントにある通り、**長さ 0 の read/write はフレームワークが既定で成功完了させる**ので
  ここには来ません

### 方向感覚: Read の「出力」・Write の「入力」

混乱しやすい重要ポイントです。**主語はドライバー**です:

| 操作 | データの流れ | ドライバーから見ると | 取得 API |
|---|---|---|---|
| ReadFile | ドライバー → アプリ | 結果を**出力**する | `WdfRequestRetrieveOutputMemory` |
| WriteFile | アプリ → ドライバー | データが**入力**される | `WdfRequestRetrieveInputMemory` |

### 中身

```c
status = WdfRequestRetrieveOutputMemory(Request, &memory);
if(NT_SUCCESS(status) ) {
    //
    // Copy data into the memory buffer using WdfMemoryCopyFromBuffer
    //
}

WdfRequestCompleteWithInformation(Request, status, bytesCopied);
```

1. 要求からアプリの受け取りバッファ（を包む WDFMEMORY）を取得
2. **本来ならここでデータをコピーするが、simple 版は何もしない**
   （コメントで「WdfMemoryCopyFromBuffer を使え」とヒントだけ書いてある — **演習 3 で実装します**）
3. `WdfRequestCompleteWithInformation(Request, status, bytesCopied)` で要求を完了

### WdfRequestCompleteWithInformation — 最重要 API

- 要求の**完了**を宣言する。これでアプリ側の `ReadFile` が返る
- 第 3 引数（Information）= 転送バイト数。アプリの `ReadFile` の
  `lpNumberOfBytesRead` にそのまま入る。simple 版は `bytesCopied = 0` なので
  「成功したが 0 バイト」になる
- **すべての WDFREQUEST は誰かが必ず完了させなければならない**。
  完了し忘れるとアプリは永遠に待ち続け、デバイス削除もブロックされる

---

## 5. ToasterEvtIoWrite（293〜354 行目）

Read の対称形です。

```c
status = WdfRequestRetrieveInputMemory(Request, &memory);
if(NT_SUCCESS(status) ) {
    // コメント: データを取り出す 3 つの方法の説明だけ書いてある
    bytesWritten = Length;
}

WdfRequestCompleteWithInformation(Request, status, bytesWritten);
```

- アプリが書いてきたデータ（入力バッファ）を取得
- **実際には読まずに捨てて**、`bytesWritten = Length` で
  「全部書けたことにして」成功完了します（`/dev/null` 的な動作）
- コメントに書いてあるバッファの取り出し方 3 通り:
  1. `WdfMemoryCopyToBuffer` — WDFMEMORY から自分のバッファへコピー
  2. `WdfRequestRetrieveInputBuffer` — 生ポインタを直接もらう
  3. `WdfMemoryGetBuffer` — WDFMEMORY から生ポインタを取り出す

> 💡 細かい違い: この関数の `#pragma alloc_text` は 35 行目で PAGE 指定されていますが、
> `PAGED_CODE();` の位置が Read では KdPrint の前、Write では後になっています。
> 動作上の差はありません（どちらも関数先頭付近で呼べばよい）。サンプルの揺らぎです。

---

## 6. ToasterEvtIoDeviceControl（357〜416 行目）

```c
VOID
ToasterEvtIoDeviceControl(
    IN WDFQUEUE     Queue,
    IN WDFREQUEST   Request,
    IN size_t       OutputBufferLength,
    IN size_t       InputBufferLength,
    IN ULONG        IoControlCode
    )
```

### 呼ばれ方

アプリの `DeviceIoControl(handle, IOCTL_XXX, inBuf, inLen, outBuf, outLen, &ret, NULL)` に対応。
IOCTL は**入力バッファと出力バッファを同時に**持てるため、引数に両方の長さが来ます。

### 中身

```c
switch (IoControlCode) {

default:
    status = STATUS_INVALID_DEVICE_REQUEST;
}

WdfRequestCompleteWithInformation(Request, status, (ULONG_PTR) 0);
```

**どの IOCTL も実装しておらず**、すべて `STATUS_INVALID_DEVICE_REQUEST`
（Win32 エラーでは `ERROR_INVALID_FUNCTION`）で拒否します。
`case IOCTL_XXX:` を足していく骨組みだけ用意されている状態です — **演習 4 で実装します**。

> 💡 featured 版では `case IOCTL_TOASTER_DONT_DISPLAY_IN_UI_DEVICE:` が実装されており、
> `toast.exe -h` がこれを呼びます。simple 版に対して `toast.exe -h` を実行すると
> この `default` に落ちてエラーが返ります。

---

## 7. このドライバーが「書いていない」もの

simple 版の学習価値は「何を書かなくて済んでいるか」にもあります。
以下はすべて **KMDF の既定動作**が処理しています:

| 書いていないもの | 既定動作 |
|---|---|
| `EvtDriverUnload` | フレームワークが後始末してアンロード |
| `IRP_MJ_CREATE` / `CLOSE`（CreateFile/CloseHandle） | 常に成功させる |
| PnP 開始・停止・取り外し（`EvtDevicePrepareHardware` 等） | 状態遷移を全部フレームワークが実施 |
| 電源 ON/OFF（`EvtDeviceD0Entry`/`D0Exit`） | S0↔Dx 遷移を自動処理 |
| デバイス削除時のオブジェクト解放 | 親子関係に従い自動削除 |

featured 版（`kmdf\func\featured\toaster.c`）は同じデバイスに対して
これらを明示的に実装した「フルオプション版」です。演習 5 で読み比べます。

## 8. 理解度チェック

02 章を終えたら、コードを見ずに答えてみてください:

1. `DriverEntry` と `ToasterEvtDeviceAdd` はそれぞれ何回呼ばれるか？ 何をきっかけに？
2. `WdfDeviceCreate` の第 1 引数がポインタのポインタなのはなぜか？
3. アプリの `ReadFile` に対応するのは Input / Output どちらのメモリか？
4. `WdfRequestCompleteWithInformation` の第 3 引数はアプリ側の何に対応するか？
5. simple 版に `toast.exe -h`（IOCTL 送信）を実行すると何が起きるか？
6. このドライバーが PnP・電源処理を書かずに済んでいる理由は？

答え合わせをしたくなったら Claude に聞いてください。
