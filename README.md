# AuroraOS

カーネルから自作している、x86-64（64ビットのIntel/AMD）向けのホビーOSです。
最終的には、中央寄せのタスクバーやスタートメニューのある、Windows 11に近い操作感のデスクトップを目指しています。
ロゴ・アイコン・フォント・壁紙はすべてオリジナルで、Microsoftの名前やロゴ、フォント、素材は使っていません。

> **今の状態：ステージ(c)「デスクトップ」まで完了**
> ロック画面 → サインイン → デスクトップ（中央寄せのタスクバー、スタートメニュー、クイック設定、通知センター、
> ウィンドウのスナップ、Alt+Tab、ライト/ダークテーマ）がマウスとキーボードで操作できます。
> 設定アプリ以外のアプリ（ブラウザ、メモ帳など）はまだ「次の段階で追加」という仮の画面です（ステージ(d)で作ります）。

## 開発の段階

| 段階 | 内容 | 状態 |
|---|---|---|
| (a) | 最小構成の起動できるISO（BIOS/UEFI、画面表示、シリアルログ） | **完了**（QEMUで確認） |
| (b) | インストーラー（SATA/IDEドライバ、パーティション、FAT32、ブートローダーの書き込み） | **完了**（QEMUで確認） |
| (c) | デスクトップ（ウィンドウ、タスクバー、スタートメニュー、マウス・キーボード、テーマ） | **完了**（QEMUで確認） |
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
Get-FileHash .\AuroraOS-0.3.0-build5-amd64.iso -Algorithm SHA256
```

表示された値が `.sha256` ファイルの中身と同じなら、ファイルは壊れていません。

## 自分でビルドする場合

### GitHub上でビルドする（おすすめ）

コードをpushするたびに、GitHub Actionsが自動でビルドとQEMUでの起動テストを行います。
手動でビルドしたいときは、**Actions** タブ → **Build AuroraOS ISO** → **Run workflow** を押します。

### Windowsでビルドする

必要なもの: [LLVM](https://github.com/llvm/llvm-project/releases)（clangとld.lld）、Python 3、QEMU（テスト用）。

```powershell
python -m pip install pycdlib pillow numpy
```

```powershell
python tools/build.py --clean
```

```powershell
python tests/qemu_test.py out/AuroraOS-0.3.0-amd64.iso --test all --mode both --disk-bus both
```

このテストは、BIOS/UEFI と SATA/IDE のすべての組み合わせで次を自動で行います。
- 「ISOから起動 → インストーラーでキーを押してインストール → ISOを外してHDDから起動 → サインインしてデスクトップ表示」
- 「インストールせずにデスクトップを起動 → スタートメニューで検索 → 設定を開く → Win+矢印でスナップ → クイック設定 → 右クリックメニュー → 通知センター → Alt+Tab → ダークテーマ → Win+Lでロック」

初回のビルドでは、フォント（Inter）をダウンロードして、アイコンと壁紙を生成します（`tools/make_assets.py`、Pillowとnumpyを使用）。

できたISOは `out/` に、テストの画面写真とシリアルログは `tests/output/` に保存されます。

### Linux（Debian/Ubuntu）でビルドする

```bash
sudo apt install clang lld python3-pip qemu-system-x86 qemu-utils ovmf
pip3 install pycdlib pillow numpy
python3 tools/build.py --clean
python3 tests/qemu_test.py out/*.iso --test all --mode both --disk-bus both
```

## VirtualBoxでの起動手順

1. VirtualBoxで **新規** を押します。
2. 名前に `AuroraOS` と入力し、「ISOイメージ」に、ダウンロードしたISOを選びます。
3. 種類（Type）は **Other**、バージョンは **Other/Unknown (64-bit)** を選びます。「自動インストール」はオフのままにします。
4. ハードウェア：メモリ **4096 MB 以上**、プロセッサー **2 以上**。UEFIで試したいときは **EFIを有効化** にチェックを入れます（入れなければBIOSで起動します）。
5. ハードディスク：**40 GB** の仮想ディスクを作成します（インストール先になります）。
6. 作成後に **設定 → ディスプレイ** を開き、ビデオメモリーを **128 MB**、グラフィックコントローラーを **VMSVGA** にします。
7. **起動** を押すと、起動メニューが5秒表示されたあと、自動で「Install AuroraOS」が始まります。
   ディスクを変更せずに試したいときは、メニューで矢印キーを押して「Try AuroraOS without installing」を選び、Enterを押します。
   インストーラーの最初の画面で **Esc** を押しても、インストールせずにデスクトップを試せます。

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
| パーティション1（最大32 GB、FAT32、EFIシステムパーティション） | `EFI/BOOT/BOOTX64.EFI`（UEFI起動用）、`boot/limine/`（起動メニュー）、`boot/kernel.elf`（カーネル）、`boot/aurora/assets.bin`（フォント・アイコン・壁紙） |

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
- 設定アプリ以外のアプリはまだ仮の画面です。ファイルマネージャーはディスクの一覧だけで、ファイルの中身はまだ見られません（ステージ(d)）。
- ネットワークとサウンドのドライバーはありません。クイック設定の「ネットワーク」は使えず、音量スライダーは見た目だけです。
- 画面の明るさとナイトライトは、OSが画面の色を計算し直して表現しています（モニター自体の明るさは変わりません）。
- 解像度は起動時にブートローダーが選んだもので固定です（変更する画面はまだありません）。
- 時計はPCの時計（RTC）をそのまま表示します。タイムゾーンの設定はまだないので、VirtualBoxやQEMUでは多くの場合UTC（日本時間の9時間前）になります。
- ユーザーは1人だけで、パスワードはありません。設定は再起動すると元に戻ります（保存の仕組みはステージ(d)以降）。
- スナップレイアウトは、最大化ボタンにマウスを乗せるか **Win+Z** で出ます。

### キーボードショートカット

| キー | 動作 |
|---|---|
| Win | スタートメニューを開く／閉じる（そのまま文字を打つと検索） |
| Win+E | ファイル |
| Win+I | 設定 |
| Win+A | クイック設定 |
| Win+N | 通知センターとカレンダー |
| Win+D | デスクトップを表示／元に戻す |
| Win+L | ロック |
| Win+Z | スナップレイアウト |
| Win+←/→ | ウィンドウを画面の左半分／右半分にスナップ |
| Win+↑/↓ | 最大化／元に戻す・最小化 |
| Alt+Tab | ウィンドウの切り替え（Shiftで逆順） |
| Alt+F4 | ウィンドウを閉じる |
| Esc | メニューを閉じる |

## フォルダ構成

```
kernel/src/      カーネルのソースコード（C言語）
kernel/linker.ld カーネルのリンカースクリプト
boot/limine.conf 起動メニュー（Limineブートローダー）の設定
tools/build.py   ビルドスクリプト（コンパイル → リンク → 素材の生成 → ISO作成）
tools/make_assets.py  フォント・アイコン・壁紙をまとめた assets.bin を作るスクリプト
tests/qemu_test.py  QEMUで起動・インストール・デスクトップ操作を自動テストするスクリプト
.github/workflows/build.yml  GitHub Actionsのビルド設定
```

## 使っている外部ソフト

- [Limine](https://github.com/limine-bootloader/limine) v12.12.0 — ブートローダー（BSD 2-Clause License）。ビルド時に公式リリースからダウンロードし、SHA-256で検証しています。
  `kernel/src/limine.h` は Limine boot protocol のヘッダーです（0BSD License）。
- [pycdlib](https://github.com/clalancette/pycdlib) — ISOファイルの作成に使っています（LGPL、ビルド時のみ使用）。
- [Inter](https://github.com/rsms/inter) v4.1 — 画面の文字のフォントです（SIL Open Font License 1.1）。ビルド時に公式リリースからダウンロードし、SHA-256で検証してから文字の画像に変換しています。ライセンス文は `assets.bin` の中にも入れています。
- [Pillow](https://python-pillow.org/)、[NumPy](https://numpy.org/) — アイコンと壁紙の生成に使っています（ビルド時のみ）。
- アイコン、壁紙、カーソル、ロゴはすべてこのリポジトリのスクリプトがプログラムで描いたオリジナルです。
