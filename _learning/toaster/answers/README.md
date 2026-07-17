# answers/ — 演習の模範解答

> ⚠ **自力で演習を解いてから**読んでください。

| ファイル | 内容 |
|---|---|
| `演習1-模範解答.md` 〜 `演習5-模範解答.md` | 各演習の解答と解説（レビュー観点・ありがちな間違い付き） |
| `src/toaster.c` | **全演習（1〜5）適用済み**の完成版 toaster.c |
| `src/toaster.h` | FDO_DATA へのメンバー追加済み（演習 2・3） |
| `src/public.h` | IOCTL_TOASTER_GET_STATS / TOASTER_STATS 追加済み（演習 4） |

`src/` の 3 ファイルは、実際にサンプルツリーへ適用して
**Debug/x64 でビルドが通ること（wdfsimple / wdffeatured の両方）を検証済み**です
（2026-07-17、VS2019 + WDK 10.0.19041）。
自分の解答と diff を取りたい場合:

```powershell
git diff --no-index _learning\toaster\answers\src\toaster.c general\toaster\toastDrv\kmdf\func\simple\toaster.c
```

コード中の `[Ex.N]` コメントが「演習 N で追加した箇所」の目印です。
