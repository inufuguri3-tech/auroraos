# AuroraOS

カーネルから自作している、x86-64（64ビットのIntel/AMD）向けのホビーOSです。
最終的には、中央寄せのタスクバーやスタートメニューのある、Windows 11に近い操作感のデスクトップを目指しています。
ロゴ・アイコン・フォント・壁紙はすべてオリジナルで、Microsoftの名前やロゴ、フォント、素材は使っていません。

> **今の状態：ステージ(b)「インストーラー」まで完了**
> インストールディスク（ISO）から起動すると、インストーラーが仮想ハードディスクにAuroraOSを書き込みます。
> そのあとは、ISOを外してもハードディスクから起動します（BIOS・UEFIの両方）。
> まだデスクトップとマウス操作はありません。インストーラーはキーボードで操作します。

## 開発の段階

| 段階 | 内容 | 状態 |
|---|---|---|
| (a) | 最小構成の起動できるISO（BIOS/UEFI、画面表示、シリアルログ） | **完了**（QEMUで確認） |
| (b) | インストーラー（SATA/IDEドライバ、パーティション、FAT32、ブートローダーの書き込み） | **完了**（QEMUで確認） |
| (c) | デスクトップ（ウィンドウ、タスクバー、スタートメニュー、マウス・キーボード、テーマ） | 未着手 |
| (d) | アプリと仕上げ | 未着手 |

## ISOのダウンロード（ビルド済みのものを使う場合）

1. このリポジトリのページ上部にある **Actions** タブを開きます。
2. 一覧から、緑のチェックマークが付いた一番新しい「Build AuroraOS ISO」をクリックします。
3. 下の方の **Artifacts** にある `AuroraOS-iso-build…` をクリックして、zipをダウンロードします（GitHubへのログインが必要です）。
4. zipを展開すると `AuroraOS-…-amd64.iso` と `.sha256` ファイルが入っています。

`v` で始まるタグ（例: `v0.1.0`）を作ると、**Releases** ページにもISOが添付されます。こちらはログインしなくてもダウンロードできます。

### チェックサムの確認（任意）

PowerShellでISOのあるフォルダに移動して、次のコマンドを実行します。

```powershell
Get-FileHash .\AuroraOS-0.2.0-build2-amd64.iso -Algorithm SHA256
```

表示された値が `.sha256` ファイルの中身と同じなら、ファイルは壊れていません。

## 自分でビルドする場合

### GitHub上でビルドする（おすすめ）

コードをpushするたびに、GitHub Actionsが自動でビルドとQEMUでの起動テストを行います。
手動でビルドしたいときは、**Actions** タブ → **Build AuroraOS ISO** → **Run workflow** を押します。

### Windowsでビルドする

必要なもの: [LLVM](https://github.com/llvm/llvm-project/releases)（clangとld.lld）、Python 3、QEMU（テスト用）。

```powershell
python -m pip install pycdlib
```

```powershell
python tools/build.py --clean
```

```powershell
python tests/qemu_test.py out/AuroraOS-0.2.0-amd64.iso --test all --mode both --disk-bus both
```

このテストは、BIOS/UEFI と SATA/IDE のすべての組み合わせで「ISOから起動 → インストーラーでキーを押してインストール → ISOを外してHDDから起動」までを自動で行います。

できたISOは `out/` に、テストの画面写真とシリアルログは `tests/output/` に保存されます。

### Linux（Debian/Ubuntu）でビルドする

```bash
sudo apt install clang lld python3-pip qemu-system-x86 qemu-utils ovmf
pip3 install pycdlib
python3 tools/build.py --clean
python3 tests/qemu_test.py out/*.iso --test all --mode both --disk-bus both
```

## VirtualBoxでの起動手順

1. VirtualBoxで **新規** を押します。
2. 名前に `AuroraOS` と入力し、「ISOイメージ」に、ダウンロードしたISOを選びます。
3. 種類（Type）は **Other**、バージョンは **Other/Unknown (64-bit)** を選びます。「自動インストール」はオフのままにします。
4. ハードウェア：メモリ **4096 MB 以上**、プロセッサー **2 以上**。UEFIで試したいときは **EFIを有効化** にチェックを入れます（入れなければBIOSで起動します）。
5. ハードディスク：**40 GB** の仮想ディスクを作成します（ステージ(b)のインストーラーで使う予定です。今はまだ使いません）。
6. 作成後に **設定 → ディスプレイ** を開き、ビデオメモリーを **128 MB**、グラフィックコントローラーを **VMSVGA** にします。
7. **起動** を押すと、起動メニューが5秒表示されたあと、自動で「Install AuroraOS」が始まります。
   ディスクを変更せずに試したいときは、メニューで矢印キーを押して「Try AuroraOS without installing」を選び、Enterを押します。

### インストールの手順

1. 「Welcome」画面で **Enter** を押します。
2. 「Choose a disk」画面で、上下の矢印キーでディスクを選び、**Enter** を押します。
3. 「Ready to install」画面で **Y** を押します。**選んだディスクの中身はすべて消えます。**
4. 進行状況のバーが100%になり「All done!」と表示されたら、VirtualBoxのメニューで
   **デバイス → 光学ドライブ → 仮想ドライブからディスクを除去** を選んで、ISOを取り外します。
5. **Enter** を押すと再起動し、ハードディスクからAuroraOSが起動します。

インストーラーが作るディスクの中身（MBR方式）:

| 場所 | 内容 |
|---|---|
| 先頭（LBA 0〜62） | Limineのブートコード（BIOS起動用） |
| パーティション1（最大32 GB、FAT32、EFIシステムパーティション） | `EFI/BOOT/BOOTX64.EFI`（UEFI起動用）、`boot/limine/`（起動メニュー）、`boot/kernel.elf`（カーネル） |

40 GBのディスクの場合、残りの約8 GBは今は使いません（今後のステージで使う予定です）。

> 注意: 動作確認はQEMUで行っています。VirtualBoxでの動作はまだ確認できていません。
> このリポジトリの作者のPCでは、VirtualBox 7.2.20がWindows側の証明書チェック（`VERR_CR_X509_CPV_NOT_VALID_AT_TIME`）で、どのVMも起動できない状態でした。
> 同じエラーが出る場合は、VirtualBoxを最新版に更新してください。

## Windows 11との違い

- **Windowsのプログラム（.exe）は動きません。** AuroraOSのカーネルとAPIは完全に独自のもので、Windowsとの互換性はありません。
- Linux用のアプリも動きません。AuroraOS用に作ったアプリだけが動きます。
- 本物のWebブラウザ（Chrome、Firefoxなど）、Office、ゲームなどの既存ソフトは動きません。アプリは自作の簡単なもの（メモ帳、電卓、ファイル表示など）になる予定です。
- ハードウェア対応は、VirtualBox・QEMUで使われる仮想ハードウェア（SATA/IDEディスク、PS/2キーボード）に限られます。実機での動作は想定していません。
- インストーラーは英語表示で、ディスク全体を消して使う方式だけです。Windowsとのデュアルブートやパーティションの手動設定はできません。
- 現時点ではデスクトップ画面もまだありません（ステージ(c)で作ります）。

## フォルダ構成

```
kernel/src/      カーネルのソースコード（C言語）
kernel/linker.ld カーネルのリンカースクリプト
boot/limine.conf 起動メニュー（Limineブートローダー）の設定
tools/build.py   ビルドスクリプト（コンパイル → リンク → ISO作成）
tests/qemu_test.py  QEMUでBIOS/UEFI起動を自動テストするスクリプト
.github/workflows/build.yml  GitHub Actionsのビルド設定
```

## 使っている外部ソフト

- [Limine](https://github.com/limine-bootloader/limine) v12.12.0 — ブートローダー（BSD 2-Clause License）。ビルド時に公式リリースからダウンロードし、SHA-256で検証しています。
  `kernel/src/limine.h` は Limine boot protocol のヘッダーです（0BSD License）。
- [pycdlib](https://github.com/clalancette/pycdlib) — ISOファイルの作成に使っています（LGPL、ビルド時のみ使用）。
