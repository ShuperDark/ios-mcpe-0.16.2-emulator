# iOS MCPE (v0.16.2) Emulator

Windows 10 / 11 (x64) 上で iOS 版 Minecraft Pocket Edition 0.16.2 (arm64) を動かすエミュレータです。
iOS 全体ではなく、ゲームが使う部分だけを実装しています。

## 仕組み

| 層 | 実装 |
|---|---|
| CPU | [dynarmic](external/dynarmic) による ARM64 → x86-64 JIT（スレッドごとに1インスタンス） |
| メモリ | ゲストのアドレス = ホストのアドレス（ポインタをそのまま共有） |
| ローダ | 自前の Mach-O ローダ（rebase / bind / lazy bind / weak bind / TLV） |
| libSystem | ホスト側 HLE（libc, stdio, pthread, mach, dyld, sysctl, BSD ソケット → Winsock） |
| OpenGL ES 2.0 | ホスト側 HLE → デスクトップ OpenGL 4.x 互換プロファイル（GLSL ES はそのまま、失敗時は変換） |
| libc++ / libc++abi / libunwind | LLVM のソースを arm64 向けにビルドしたゲスト用 dylib（Apple の ABI に合わせた設定） |
| Objective-C ランタイム | 自作（`guest/libobjc`、objc_msgSend は arm64 アセンブリ） |
| libdispatch, Foundation, CoreFoundation, UIKit, QuartzCore, EAGL, CoreGraphics, AudioToolbox など | 自作の最小実装（`guest/`、Objective-C） |
| zlib | 公式ソースをゲスト用にビルド |
| iPhone への画面出力 | 内蔵の HTTP / WebSocket サーバー（`remote.cpp`）から Safari に JPEG の映像と PCM の音声を送り、タッチと文字入力を受け取る |
| Mod | `mods\*.dylib`（arm64）をゲームと一緒に読み込み、関数フックなどの API（`hle_mod.cpp`）を提供 |
| シェーダー | Java 版のシェーダーパック（OptiFine 形式の .zip）を OpenGL の層で動かす（`shaderpack.cpp`）。設定画面の選択肢と OptiFine 風のビデオ設定の画面は `guest/EmuShaders`、その値は `vopts.cpp` |
| デバッグ画面・タッチ操作のボタン | Java 版の F3 画面、F2 のメッセージと、タッチ操作の F1・F2・F3・F5・C ボタンと Mod のボタン（`guest/EmuShaders/debug_screen.cpp`。ゲームの HUD とタッチ操作に追加） |
| スクリーンショット・画面録画 | F2 で PNG、F2 長押しで MP4（`window.cpp`。データフォルダの `screenshots`） |

`guest/` 以下は zig 同梱の clang で arm64 Mach-O にビルドされ、エミュレータがゲームと一緒にロードします。
ホスト ↔ ゲストの橋渡しは `svc #n` スタブ（`hle.h` の `HLE_FUNC` マクロ）です。

ゲーム固有の調整：HockeyApp（クラッシュレポータ）は無効化。Xbox Live / Realms / ストアは使えません。
PC 版と同じキーボード・マウス操作、LAN マルチプレイ（IP 指定での参加も可）、iPhone のブラウザへの画面出力・タッチ操作・音声（Wi-Fi / USB）、
自分のスキン画像の取り込み、Mod、Java 版のシェーダーパック（影 Mod）が使えます（下記）。

## 必要なもの

- Windows 10 / 11（x64）
- Visual Studio 2022 / 2026 と、ワークロード「C++ によるデスクトップ開発」
  （「Windows 用 C++ CMake ツール」を含む。CMake と Ninja は Visual Studio に付属）
- Python 3（[python.org](https://www.python.org/) 版。`py` コマンドが使えること）。初回ビルドで `ziglang` を pip で自動インストールします
- 自分で用意した、復号済みの `Minecraft PE 0.16.2`（iOS 版）の .ipa

App Store から入手したままの暗号化された .ipa（FairPlay DRM）は動きません。暗号化の解除には、その Apple ID で認証された
実機の iOS が持つ鍵が必要で、Windows 上では解除できないためです（エミュレータは暗号化を検出すると、その旨を表示して終了します）。

**.ipa（ゲーム本体）はこのリポジトリにも、ビルドした exe にも含まれていません。** 著作権の都合で配布できないため、各自で用意して `ipa\` フォルダに置いてください。
エミュレータは起動時に、exe のフォルダから親フォルダへ順に `ipa\*.ipa` を探します（`--ipa <ファイル>` で直接指定も可）。
ゲームは初回起動時に `%LOCALAPPDATA%\iOS-MCPE-0.16.2\app\` に展開されます。

## ソースからのビルドとデバッグ（Visual Studio）

GitHub から取得した場合も、この手順でビルド・デバッグできます。

### 1. 準備

```bat
git clone <このリポジトリの URL> "iOS MCPE(v0.16.2) Emulator"
```

`ipa\` フォルダに .ipa を置きます（例: `ipa\Minecraft PE 0.16.2.ipa`。ファイル名は自由です）。
外部ソース（dynarmic とその依存ライブラリ、Boost ヘッダ、zlib、minimp3、stb_vorbis）は `external\` に入っているので、追加のダウンロードは不要です。

### 2. Visual Studio で開く

1. Visual Studio を起動し、「ローカル フォルダーを開く」（または「ファイル → 開く → フォルダー」）でリポジトリのフォルダを開きます。
   （CMake プロジェクトです。`.sln` で開きたい場合は下の「ソリューションで開く」を参照）
2. CMake の構成が自動で始まります。出力ウィンドウに `CMake generation finished` と出るまで待ちます（初回は数分）
3. ツールバーで構成を選びます
   - `x64 Debug`：エミュレータ本体を最適化なしでビルド（ブレークポイント・ステップ実行用。JIT だけは最適化されるので、動作は Release とほぼ同じ速さです）
   - `x64 Release`：遊ぶとき・速度を測るとき
   - `Visual Studio solution (.sln / .slnx)` はフォルダー表示では使いません（下の `make_sln.bat` 用）
4. スタートアップ項目（▶ の横）で `iOSMCPE-Emulator.exe` を選びます（CMake のターゲット名は `CMakeTarget`）

#### ソリューション（.slnx / .sln）で開く

従来の Visual Studio ソリューションとして開きたい場合は、リポジトリの `make_sln.bat` をダブルクリックします。
`out\build\vs-solution\` にソリューションが作られ、Visual Studio で開きます
（Visual Studio 2026 では `iOS MCPE(v0.16.2) Emulator.slnx`、2022 では `.sln`。インストールされている最新の Visual Studio が使われます）。

- スタートアップ プロジェクトは最初から `CMakeTarget`（`iOSMCPE-Emulator.exe`）なので、構成（`Debug` / `Release`）を選んで F5 でデバッグできます
- ゲスト用ライブラリのビルドとコピーも、ソリューションのビルドに含まれています
- できた exe：`out\build\vs-solution\iOS MCPE(v0.16.2) Emulator\Debug\iOSMCPE-Emulator.exe`（Release は `Release\`）
- コマンドライン引数は、ソリューション エクスプローラーで `CMakeTarget` を右クリック →「プロパティ → デバッグ → コマンド引数」に、
  環境変数は同じ画面の「環境」に `名前=値` の形で書きます（構成を「すべての構成」にすると Debug / Release の両方に入ります。
  設定は `out\build\vs-solution\iOS MCPE(v0.16.2) Emulator\CMakeTarget.vcxproj.user` に保存され、`make_sln.bat` で作り直しても残ります）
- `CMakeLists.txt` を変更したときは、ビルド時に自動で再生成されます（ファイルを追加したときも `CMakeLists.txt` に書けば反映されます）

### 3. ビルド・実行・デバッグ

| 操作 | 方法 |
|---|---|
| ビルド | 「ビルド → すべてビルド」（Ctrl+Shift+B） |
| デバッグ実行 | F5（ブレークポイント、例外での停止、変数の確認が使えます） |
| デバッグなしで実行 | Ctrl+F5 |
| ビルドのやり直し | 「プロジェクト → CMake キャッシュを削除して再構成」→ すべてビルド |

- ゲスト用ライブラリ（`guest\`、zig でビルドする自作の iOS ランタイム）も、同じビルドの中で `guest\build.py` が自動的にビルドします
- できた exe：`out\build\x64-debug\iOS MCPE(v0.16.2) Emulator\iOSMCPE-Emulator.exe`（Release は `x64-release`）。
  同じフォルダに `guest\`（ゲスト用ライブラリ）と `remote.html`（iPhone 用ページ）がコピーされます
- コマンドライン引数や環境変数を付けてデバッグするには、ソリューション エクスプローラー（フォルダー表示）で
  ルートの `CMakeLists.txt` を右クリック →「デバッグと起動の設定を追加」→ `iOSMCPE-Emulator.exe` を選び、作られた `launch.vs.json` に書きます

```json
      "args": [ "--data", "${env.LOCALAPPDATA}\\iOS-MCPE-0.16.2-2",
                "--app", "${env.LOCALAPPDATA}\\iOS-MCPE-0.16.2\\app\\Payload\\minecraftpe.app" ],
      "env": { "EMU_NET_PORT_OFFSET": "10", "EMU_SHOW_FPS": "1" }
```

  （Visual Studio が作った構成の中に、上の `args` / `env` を追記します。上の例は、同じ PC で 2 台目を起動して LAN ゲームに参加する設定です。
  構成を 2 つ書くと、スタートアップ項目で切り替えられます。「マルチプレイ（LAN）」の節を参照）

- ブレークポイントが効くのはエミュレータ本体（`iOS MCPE(v0.16.2) Emulator\` の C++）だけです。
  ゲームと `guest\` のコードは arm64 として JIT で実行されるため、Visual Studio では止められません（`emulator.log` のログで確認します）
- ゲームのクラッシュ時は `emulator.log` にゲスト側のレジスタとバックトレースが出ます

コマンドラインでビルドする場合（Visual Studio は開かなくてよい）：

```bat
build.bat            :: Release
build.bat debug      :: Debug
make_sln.bat         :: Visual Studio ソリューションを作って開く
```

### デバッグ実行を軽くするには

Debug 構成ではエミュレータ本体は最適化なし、JIT（dynarmic とその依存ライブラリ）だけ最適化してビルドします。
JIT まで最適化なしにすると、ゲームのコードを初めて実行するたびの変換に数秒かかり、起動が 15 秒、ワールドの読み込みが 45 秒ほどになるためです（現在はどちらも Release とほぼ同じ）。

- 遊ぶだけなら構成を `x64 Release` にする（Release でもシンボル付きなので、デバッガでの例外の確認やスタックトレースは使えます）
- 「デバッグ → オプション → 全般 → デバッグ中に診断ツールを有効にする」をオフにする（デバッグ中の CPU / メモリの常時計測が止まります）
- 出力ウィンドウ / コンソールに大量のログを出す `-v` は付けない

## GitHub に公開するとき

`.gitignore` で、次のものはコミットされないようにしてあります。

| 除外するもの | 理由 |
|---|---|
| `ipa\*.ipa`（`*.ipa` すべて） | ゲーム本体（著作物）。`ipa\README.txt` だけを残します |
| `out\` | ビルド結果（exe、ゲスト用ライブラリ）。各自がビルドします |
| `.vs\`, `CMakeUserPresets.json` | Visual Studio の個人設定・キャッシュ |
| `mod-template\out\` | Mod のビルド結果 |
| `external\boost.tar.gz` | 展開済みの `external\boost_1_86_0\` があれば不要（142MB で GitHub の 1 ファイル 100MB 制限を超えます） |

ゲームのデータ（展開したゲーム、ワールド、設定）は `%LOCALAPPDATA%\iOS-MCPE-0.16.2\` にあり、リポジトリの中には入りません。

**`external\` の中の git リポジトリについて**：`external\dynarmic`（とその `externals\` の中の fmt, mcl, robin-map, xbyak, zycore, zydis）と
`external\zlib` は、それぞれ取得元の git リポジトリのままになっています。そのまま `git add` すると中身ではなく
「空のサブモジュール」として記録され、clone した人がビルドできません。また dynarmic にはこのエミュレータ用の変更
（`src\dynarmic\backend\x64\a64_interface.cpp`）があります。公開するリポジトリに中身ごと入れるため、最初のコミットの前に
それらの `.git` を削除してください（取得元の履歴は不要になります。リポジトリのフォルダごとバックアップしてから行うと安全です）。

PowerShell で（`.git` はフォルダのものとファイルのもの〈サブモジュール〉の両方があります）：

```powershell
cd "<リポジトリのフォルダ>"
Get-ChildItem external -Recurse -Force -Filter .git | Remove-Item -Recurse -Force
git init
git add .
git status   # ipa\*.ipa や out\ が含まれていないことを確認
git commit -m "Initial commit"
```

exe を配布する場合（GitHub の Releases など）は、`iOSMCPE-Emulator.exe` と同じフォルダの `guest\` と `remote.html` を一緒に入れ、.ipa は入れないでください。
使う人は exe の隣（またはその親フォルダ）の `ipa\` に自分の .ipa を置きます。

第三者のソースのライセンス：dynarmic（0BSD）、fmt / mcl / robin-map / zycore / zydis（MIT）、xbyak（BSD-3-Clause）、
Boost（Boost Software License 1.0）、zlib（zlib License）、minimp3（CC0）、stb_vorbis（MIT またはパブリックドメイン）。ゲスト用 libc++ は zig に同梱の LLVM libc++（Apache-2.0 WITH LLVM-exception）からビルドします。
このプロジェクト自体（`external\` 以外）は MIT License です（`LICENSE`）。

## 実行

```bat
"out\build\x64-release\iOS MCPE(v0.16.2) Emulator\iOSMCPE-Emulator.exe"
```

初回は `ipa/` の .ipa を展開します（下記の `app\`）。

### データの保存先

すべて `%LOCALAPPDATA%\iOS-MCPE-0.16.2\`（例: `C:\Users\<ユーザー名>\AppData\Local\iOS-MCPE-0.16.2\`）の下です。`--data <フォルダ>` で起動すると、そのフォルダが代わりに使われます。

| 場所 | 内容 |
|---|---|
| `controls.ini` | **キー設定・マウス感度・フルスクリーン・フレームレート・画面の種類・iPhone への画面出力**（「キー設定」の節を参照） |
| `emulator.log` | ログ（起動のたびに作り直し） |
| `screenshots\` | F2 のスクリーンショット（`.png`）と F2 長押しの画面録画（`.mp4`）（起動時に作られます） |
| `mods\` | Mod（`*.dylib`。「Mod の作り方」の節を参照。無ければ作ってください） |
| `shaders\` | **シェーダーパック**（Java 版の `.zip`。起動時に自動で作られます。「シェーダー（影 Mod）」の節を参照） |
| `shaders.txt` | 使っているシェーダーパック（設定画面で選ぶと書き換わります） |
| `shaders\<パック名>.zip.txt` | パックごとの「シェーダーのオプション設定」で変えた値（OptiFine と同じ形式。既定から変えた項目だけ。全部既定に戻すと消えます） |
| `optionsof.txt` | 「設定 → ビデオ」のビデオ設定（OptiFine 風の項目。「ビデオ設定（OptiFine 風）」の節を参照） |
| `app\Payload\minecraftpe.app\` | .ipa から展開したゲーム本体（読み取り専用として扱います。消すと次回起動時に展開し直します） |
| `home\` | ゲームから見た iOS のアプリのホームフォルダ |
| `home\Documents\games\com.mojang\minecraftWorlds\` | **ワールド**（1 フォルダ = 1 ワールド。名前は `levelname.txt`） |
| `home\Documents\games\com.mojang\minecraftpe\options.txt` | ゲーム内の設定（GUI スケール、描画距離、プレイヤー名 `mp_username` など） |
| `home\Documents\games\com.mojang\minecraftpe\custom.png` | 自分で選んだスキン（「スキンの変更」の節を参照） |
| `home\Documents\games\com.mojang\minecraftpe\external_servers.txt` | IP 指定で追加したサーバーの一覧 |
| `home\Documents\games\com.mojang\minecraftpe\clientId.txt` | この端末のクライアント ID |
| `home\Documents\games\com.mojang\minecraftpe\global_resource_packs.json` | 有効なリソースパックの一覧 |
| `home\Documents\games\com.mojang\resource_packs\` / `behavior_packs\` | 追加したリソースパック / ビヘイビアパック |
| `home\Documents\internal\` | ゲームの内部データ |
| `home\Library\Preferences\com.mojang.minecraftpe.plist` | アプリの設定（NSUserDefaults） |
| `home\Library\Keychain.plist` | キーチェーン（端末 ID など） |
| `home\Library\Caches\`, `home\tmp\` | キャッシュ・一時ファイル（消しても問題ありません） |

エミュレータ自体のファイル：`iOSMCPE-Emulator.exe` と同じフォルダの `guest\`（ゲームと一緒に読み込む自作の iOS ランタイム）と `remote.html`（iPhone に表示するページ）。

オプション: `--ipa <file>` / `--app <展開済み .app>` / `--data <データフォルダ>` / `--guest-libs <フォルダ>`（既定は exe の隣の `guest\`）/ `-v`（詳細ログ）/ `-vv`（さらに詳細）

### 操作（PC 版と同じ配置）

ワールドの中ではマウスカーソルが隠れてウィンドウ内に固定され、ゲームはキーボード＋マウスのモード（画面中央に照準、タッチ用ボタンなし）になります。
画面（インベントリ・ポーズ・チャットなど）を開くとカーソルが戻り、マウスはゲームのマウス操作として扱われます（アイテムを掴んで移動、ホイールでスクロール）。
ウィンドウからフォーカスが外れると、押していたキーとマウスは自動的に離されます。

| 入力 | 動作 |
|---|---|
| マウス移動 | 視点移動 |
| 左クリック（長押し） | ブロック破壊 / 攻撃 |
| 右クリック | ブロック設置 / 使う |
| ホイール | ホットバーの選択（画面表示中はスクロール） |
| W A S D | 移動 |
| Space | ジャンプ |
| Shift | スニーク（押している間だけ） |
| Ctrl | ダッシュ |
| E | インベントリを開く / 閉じる（E や右クリックで開いたチェスト・作業台なども E で閉じる） |
| T | チャット（Enter で送信、Esc で閉じる） |
| / | 「/」が入力された状態でチャットを開く（コマンドの入力。コマンドの一覧も出ます） |
| Q | アイテムを捨てる |
| 1〜9 | ホットバーのスロット選択 |
| F1 | GUI の表示 / 非表示 |
| F2 | スクリーンショット（Java 版と同じく `screenshots` フォルダに `2026-12-17_15.20.33.png` のような名前で保存し、「スクリーンショットをファイル名〜.pngとして保存しました」と出ます） |
| F2（長押し） | 画面録画の開始 / 終了（エミュレータ独自。0.6 秒押し続けると始まり、もう一度長押しで終わります。録画中はウィンドウのタイトルに「● 録画中」と出ます。`screenshots` フォルダに `.mp4`（映像は H.264、ゲーム内の音声は AAC。Mod の音も入ります）で保存し、「画面録画をファイル名〜.mp4として保存しました」と出ます。ffmpeg が必要です） |
| F3 | デバッグ画面の表示 / 非表示（Java 版 1.8.9 と同じ画面。下の「デバッグ画面（F3）」の節を参照） |
| F5 | 視点切り替え |
| C（押している間） | ズーム（OptiFine と同じく視野角を 1/4 にし、カメラの動きをなめらかにします。手に持ったアイテムは拡大しません） |
| Esc | ポーズ / 開いている画面を閉じる |
| 画面表示中の左クリック | 選択・アイテムを掴む / 置く |
| F11 / Alt+Enter | フルスクリーン切り替え |

キー入力はゲームが内部に持っているキーボード／マウス入力処理（Windows 10 版と共通のコード）に直接渡しています。
iOS 版の割り当てには移動キーなどが無いため、ワールド内の割り当てに上のキーを追加しています（`patches.cpp`）。

### キー設定（controls.ini）

初回起動時に `%LOCALAPPDATA%\iOS-MCPE-0.16.2\controls.ini` が作られます。メモ帳などで編集してください。

```ini
[controls]
forward     = W            ; 複数のキーはカンマ区切り (例: W, Up)
jump        = Space
sneak       = Shift
attack      = MouseLeft    ; MouseLeft / MouseRight / MouseMiddle も使えます
use         = MouseRight
inventory   = E
...
[mouse]
sensitivity = 1.0          ; 視点移動の感度
invert_y    = false        ; 上下反転
scroll_speed = 1.0         ; 画面でのホイールのスクロール量

[window]
fullscreen  = false        ; 起動時にフルスクリーン
max_fps     = auto         ; フレームレート上限 (auto = モニタのリフレッシュレート, 0 = なし)
vsync       = false        ; 垂直同期

[ui]
screens     = classic      ; classic = PC 版の画面 / pocket = スマホ版の画面

[remote]
enabled     = true         ; iPhone のブラウザへの画面出力 (false で無効)
port        = 8080         ; 待ち受けるポート (使用中なら 8081, 8082... を使います)
resolution  = 1280         ; iPhone 接続中の描画解像度 (長辺のピクセル数)
quality     = 70           ; 画質 (JPEG の品質 10-100)
fps         = 60           ; 送るフレームレートの上限
pc_audio    = false        ; iPhone 接続中も PC から音を出す (false = 音は iPhone だけ)
```

- 動作名: forward, back, left, right, jump, sneak, sprint, attack, use, inventory, chat, command, drop, perspective, hide_gui, hotbar1〜hotbar9
- `command` は「/」が入力された状態でチャットを開く動作です（ゲームの `button.console`）。この行がない古い controls.ini でも、Slash キーに割り当てられます（割り当てたくないときは `command =` と空にします）
- ゲーム内部のボタン名（例: `button.sneak_toggle = Z`）も直接書けます
- `[controls]`・`[mouse]`・`[ui]`・`max_fps` は、保存したあと次に画面を開閉したとき（ワールドに入る、インベントリを閉じるなど）に反映されます
- `fullscreen`・`vsync`・`[remote]` は、次回の起動時に反映されます
- Esc（ポーズ / 画面を閉じる）は固定です。ファイルを消すと初期設定（説明付き）で作り直されます
- 書かれていない項目は初期値になります

### 画面の種類（classic / pocket）

iOS 版は本来スマホ向けの「ポケット版」画面を使いますが、ゲーム内には Windows 10 版と同じ「PC 版」画面も入っています。
既定では PC 版画面に切り替えています（インベントリでアイテムをカーソルで掴んで移動、クリエイティブのタブと検索）。
iPhone が接続している間は、この設定にかかわらずポケット版の画面になります（下記）。
文字やボタンが小さい／大きい場合は、ゲームの「設定 → ビデオ → GUI スケール」で調整してください。

### フルスクリーンとフレームレート

F11 または Alt+Enter でボーダーレスのフルスクリーンに切り替わり、ゲームの描画解像度もモニタに合わせて変わります。
フレームは 1ms 精度のタイマーで `max_fps` に合わせて出します。既定（auto）ではモニタのリフレッシュレート（例: 165Hz なら 165fps）です。
ゲームの「設定 → ビデオ」の「最大フレームレート」で 30〜240fps・無制限を選ぶと、そちらが優先されます（「垂直同期」= `max_fps` のとおり）。
フルスクリーンは「その他の設定...」の「フルスクリーン」でも切り替えられます。
iPhone が接続している間は、`max_fps` にかかわらず 60fps になります（下記）。

### マルチプレイ（LAN）

同じネットワーク（同じ PC を含む）にいる MCPE 0.16 系のゲームと遊べます。

- **ホスト**：ワールドを開くだけで LAN に公開されます（ワールド設定の「マルチプレイ」がオンの場合）
- **参加**：「遊ぶ」→「フレンド」タブの「LAN Games」に出るワールドをクリック
- **IP アドレスを指定**：「フレンド」タブの「Add Friend」の右にあるサーバーのアイコン →「Add External Server」で、
  Server Name（任意の名前）、Server Address（IP アドレスまたはホスト名）、Port（既定 19132）を入力し、
  「Play」で接続（「Save」は一覧に追加するだけ）。追加したサーバーは「フレンド」タブに残り、次からはクリックで接続できます

同じ PC で 2 つ起動して遊ぶ（またはデバッグする）場合は、2 つ目を別のデータフォルダで起動し、ゲームが使うポートをずらしてください。
同じデータフォルダは同じ端末として扱われ、どちらもゲームのポート（UDP 19132）を使うと通信が混ざって参加できません。

```bat
set EMU_NET_PORT_OFFSET=10
iOSMCPE-Emulator.exe --data "%LOCALAPPDATA%\iOS-MCPE-0.16.2-2" --app "%LOCALAPPDATA%\iOS-MCPE-0.16.2\app\Payload\minecraftpe.app"
```

- `--app` で 1 つ目のゲーム本体（展開済み）を使うと、2 つ目のフォルダに .ipa を展開し直さずに済みます
- `EMU_NET_PORT_OFFSET=10` で、2 つ目のゲームのポートを 19142 / 19143 にずらします（参加する側だけに付けます）
- 2 つ目のフォルダの `mods\` には、使う Mod を自分でコピーしてください（Mod のビルドで自動でコピーされるのは 1 つ目の `mods\` だけです）
- `clientId.txt` は 1 つ目からコピーしないでください（同じ端末として扱われます）。`controls.ini` を 1 つ目からコピーする場合は、
  `[remote]` の `port` を変えてください（同じポートだと 2 つ目の iPhone 用の画面が使えません）
- リポジトリの `ホスト起動.bat` / `参加者起動.bat` で、1 つ目 / 2 つ目（上の設定）を起動できます（ソリューションでビルドした Release の
  exe、なければ `out\build\x64-release` の exe を使います）
- ウィンドウのタイトルの末尾に、そのエミュレータのプロセス ID（`PID: 1234`）が出ます。Visual Studio の「プロセスにアタッチ」で
  どちらのエミュレータかを見分けるのに使えます

プレイヤー名は「設定 → プロフィール」で変えられます（`home\Documents\games\com.mojang\minecraftpe\options.txt` の `mp_username`）。
Windows のファイアウォールの確認が出たら「プライベート ネットワーク」を許可してください。

### iPhone に画面を出して操作する

PC で動いているゲームの画面を、同じ Wi-Fi にいる iPhone の Safari に表示し、iPhone のタッチと日本語キーボードで操作できます。
iPhone にアプリを入れる必要はありません。

1. PC でエミュレータを起動します。ウィンドウのタイトルに `iPhone: http://192.168.x.x:8080` のようにアドレスが出ます（`emulator.log` にも出ます）
2. iPhone の Safari でそのアドレスを開きます（初回、Windows のファイアウォールの確認が出たら「プライベート ネットワーク」を許可）
3. 全画面で使うには、Safari の共有ボタン →「ホーム画面に追加」で追加したアイコンから開きます（アドレスバーが消えます）

接続している間は：

- ゲームの描画解像度が iPhone の画面の縦横比（長辺 1280 ピクセル）に変わり、PC のウィンドウには同じ画面が黒帯付きで表示されます
- ゲームはスマホ版の表示になります：画面はポケット版、ワールド内は十字キー・ジャンプなどのタッチ操作。
  接続したときに開いていた画面は、閉じて開き直すとポケット版になります
- マルチタッチに対応しています（十字キーを押しながら視点移動など）。iPhone を縦に持つと画面を 90 度回して表示します
- スニークは実機と同じく、十字キー中央のボタンをダブルタップです（もう一度ダブルタップで解除）
- 画面上のポーズボタンの右に **F1・F2・F3・F5・C** のボタンがあり、PC のキーと同じ働きをします
  （F1：GUI の表示 / 非表示、F2：スクリーンショット・長押しで画面録画の開始 / 終了、F3：デバッグ画面、F5：視点切り替え、C：押している間ズーム）。
  スクリーンショットと動画は PC のデータフォルダの `screenshots` に保存され、メッセージはタッチ操作のボタンと重ならないよう画面の左上に出ます。Mod のボタン（`emu_overlay_button`）は、F1・F2・F3・F5・C と同じゲームのタッチボタンとして画面の左上に出ます（ゲームが描くので、スクリーンショットと動画にも写ります。F2 のメッセージはその下に出ます）。
  F1 で GUI を消すとこれらのボタンも見えなくなりますが、同じ場所をもう一度タップすると元に戻ります
- 接続中はゲームを 60fps で動かします（iOS と同じ。ダブルタップの判定などがフレーム数で行われるため）
- 文字入力欄（チャット、ワールド名、サーバーのアドレスなど）を選ぶと iPhone の画面上部に入力欄が出ます。
  それをタップすると iPhone のキーボードが開きます（iOS は、タップしないとキーボードを開けない仕様です）。
  日本語入力（変換）も使え、キーボードの改行キーがゲームの Enter です
- PC のマウス操作はゲームに送りません（キーボードは使えます）。iPhone を閉じる / Safari を閉じると PC 版の表示と操作に戻ります
- 音は iPhone から出ます（最初に画面をタップしたときに鳴り始めます。iOS は、タップするまでページの音を出せない仕様です）。
  接続中は PC の音は止まります（`[remote]` の `pc_audio = true` で両方から出ます）。iPhone のマナーモード中も鳴ります
- 接続できる iPhone は 1 台で、別の端末が接続すると前の端末は切断されます

ワールド一覧のワールドは、1 回目のタップで選択され、もう 1 回タップすると開きます（ゲーム側の動作です）。

iTunes の「Wi-Fi 経由でこの iPhone と同期」（iPhone との同期・バックアップ用の接続）には、PC の画面を iPhone に出したり、
iPhone から PC を操作したりする機能がありません。そのため Wi-Fi 同期は使わず、iPhone のブラウザに直接映像を送っています。
同期の設定がオン／オフどちらでも使えます。

接続できるのは同じ LAN 内（プライベート IP アドレス）の端末だけです。LAN 内の誰でもアドレスを開けば操作できるので、
不要なときは `controls.ini` の `[remote]` で `enabled = false` にしてください。
映像が重い / カクつくときは `resolution`（例: 960）や `quality`（例: 50）を下げてください。

#### ケーブル（USB）で接続する

Wi-Fi より遅延が少なくなります。iPhone 側にアプリは不要ですが、iPhone の「インターネット共有」（テザリング）を USB で使います。
これは、ケーブルだけでは iPhone の Safari から PC に接続する経路がなく、iPhone と PC の間にネットワークを作る方法が
インターネット共有しかないためです（iTunes の同期用の接続は、iPhone から PC へは使えません）。

1. iPhone を PC にケーブルで接続し、iPhone の「設定 → インターネット共有 → ほかの人の接続を許可」をオンにします
   （「このコンピュータを信頼しますか？」と出たら「信頼」）。PC に「Apple Mobile Device Ethernet」というネットワークが追加されます
2. 数秒後、エミュレータのウィンドウのタイトルが `iPhone USB: http://172.20.10.x:8080` になります（`emulator.log` にも出ます）。
   タイトルに `(USB: iPhone のインターネット共有がオフ)` と出ている場合は、ケーブルはつながっていますが iPhone 側で共有が
   有効になっていません（「ほかの人の接続を許可」がオフ、モバイルデータ通信がオフ、など）。`(USB: iPhone からのアドレス待ち)` は数秒待ってください
3. iPhone の Safari でその `USB:` のアドレスを開きます。接続中のタイトルは `iPhone 接続中 (USB)` になります

注意：

- インターネット共有は携帯電話会社の契約・SIM によっては使えません（設定に項目が出ない場合など）
- 数分で USB 接続が切れる場合は、Windows の USB の省電力機能で切断されている可能性があります（管理者権限が必要）：
  - 「コントロール パネル → 電源オプション → プラン設定の変更 → 詳細な電源設定の変更 → USB 設定 → USB のセレクティブ サスペンドの設定」を「無効」
  - 「デバイス マネージャー → ネットワーク アダプター → Apple Mobile Device Ethernet → プロパティ → 電源の管理」の
    「電力の節約のために、コンピューターでこのデバイスの電源をオフにできるようにする」をオフ
  - 切れてしまったら、iPhone の「ほかの人の接続を許可」を一度オフにしてからオンにすると、つながり直します
  - USB 接続がつながった / 切れた時刻は、Windows の「イベント ビューアー → アプリケーションとサービス ログ → Microsoft → Windows →
    NetworkProfile → Operational」でも確認できます
- Windows はこの新しいネットワークを「パブリック ネットワーク」として扱うことがあります。つながらないときは、
  Windows の「設定 → ネットワークとインターネット → イーサネット（Apple Mobile Device Ethernet）」で「プライベート ネットワーク」にするか、
  ファイアウォールの確認で「パブリック ネットワーク」も許可してください
- エミュレータの通信は PC と iPhone の間だけで、モバイル通信は使いません。ただし PC に有線 LAN / Wi-Fi が無いと、
  Windows がインターネット接続に iPhone のモバイル通信を使います

### デバッグ画面（F3）

ワールドの中で F3（iPhone 接続中は画面上の F3 ボタン）を押すと、Java 版 1.8.9 のデバッグ画面と同じ形式で情報を表示します
（ゲームのフォントで、行ごとに灰色の半透明の背景。もう一度押すと消えます。ワールドを出入りしてもそのままです）。

| 場所 | 表示する内容 |
|---|---|
| 左 | バージョン（Mod を読み込んでいるときは `0.16.2/5 mods` のように Mod の数、無いときは `0.16.2/vanilla`）、フレームレートと 1 秒間のチャンク更新数、`XYZ`（足元の座標）、`Block`、`Chunk`（チャンク内の位置とチャンクの座標）、`Facing`（向いている方角・軸の向き・ヨー / ピッチ）、`Biome`、`Light`（明るさ・空の光・ブロックの光）、`Local Difficulty`（地域難易度と日数）、`Looking at`（見ているブロックの座標） |
| 右 | エミュレータ（Java 版の `Java:` の代わり）、メモリ（`Mem`：使用中 / PC の物理メモリ、`Allocated`：確保済み）、`CPU`、`Display`（描画解像度と GPU のメーカー）、GPU 名、OpenGL のバージョン、見ているブロックの名前（`minecraft:stone` など）とデータ値 |

- `Local Difficulty` は Java 版と同じ計算です。ただし MCPE はチャンクの滞在時間を記録しないため、その分は 0 として計算します
- Java 版の `C:`・`E:`・`P:`・`MultiplayerChunkCache` の行（Java 版の描画処理の内部の統計）と、F3 中に照準が 3 本の軸に変わる表示はありません
- ブロックの状態は、Java 版のプロパティ（`variant: granite` など）の代わりにデータ値（`data: 1` など）で表示します
- GUI スケールが大きい / ウィンドウが小さく、右の列の行が左の列の行に重なるときは、右の列のその行から下を一段ずつ下げて表示します
  （Java 版は左右の列を重ねて描きますが、MCPE は同じ解像度でも GUI スケールが大きく、重なりやすいため）

### スキンの変更

自分で用意したスキン画像（64×64 または 64×32 の PNG）を使えます。

1. タイトル画面のプレイヤーの下にあるハンガーのボタン → 「Default」の 3 つ目（灰色の人形 / 前に選んだスキン）→「Choose New Skin」
2. 画像を選ぶ画面が出ます
   - PC：Windows のファイル選択画面
   - iPhone 接続中：iPhone に「画像を選ぶ」が出て、iPhone の写真やファイルから選べます
     （写真アプリ経由だと透明部分が失われることがあるので、「ファイル」から選ぶのがおすすめです）
3. 体型（腕の太さ）を選び、「Confirm」で決定します

選んだスキンは `custom.png` として保存され、次回の起動後もそのまま使われます。

### シェーダー（影 Mod）

Java 版のシェーダーパック（OptiFine / Shaders Mod 形式の `.zip`）を使えます。

1. `%LOCALAPPDATA%\iOS-MCPE-0.16.2\shaders\` に、シェーダーパックの `.zip` をそのまま入れます（フォルダは起動時に自動で作られます。展開は不要です）
2. エミュレータを起動し、設定画面の「General」→「Video」を開きます
3. 「Show Advanced Video Settings」の下の **「Shaders」** で、ラジオボタンからシェーダーパックを選びます
   （「OFF」= シェーダーなし。`.zip` が複数あるときは、その下に全部並びます）

選ぶとすぐに切り替わり（初回はシェーダーの準備に少し時間がかかります）、次回の起動後もそのまま使われます。
その下の「シェーダーの詳細設定」に、OptiFine の「シェーダーの詳細設定...」の項目（アンチエイリアス・描画の品質・陰影の品質など）と
**「シェーダーのオプション設定...」**（パック自身の設定画面）があります（「ビデオ設定（OptiFine 風）」の節を参照）。
`.zip` を追加・削除したときは、エミュレータを起動し直すと一覧に反映されます。動作を確かめたパック：kuda shaders v6.5.26、SEUS Renewed v1.0.1。

動き：

- ワールドの描画（地形・水・空・雲・エンティティ・手）を、パックの `gbuffers_*` プログラムで G バッファ（`colortex0〜7`・深度）に描き、
  太陽から見た地形で影（`shadow` プログラム）を描いたあと、`deferred*` / `composite*` / `final` で画面を作ります。GUI はその上に描かれます
- 時刻・太陽の位置（`sunPosition`、`sunPathRotation`）、カメラの位置（`cameraPosition`）、前のフレームの行列（モーションブラー・TAA 用）などの
  uniform は Java 版と同じ意味の値を渡します（`far` は描画距離のブロック数）。ゲームの地形には法線が無いので、頂点データから面の向き・接線・`mc_midTexCoord` を作ります
- `mc_Entity`（ブロック ID）は、ゲームのテクスチャアトラスの中から主なブロックの画像を探して決めています（葉・草・花・作物・
  たいまつ・グロウストーンなど。揺れる葉や草、光るブロックに使われます）。アニメーションするテクスチャ（ネザーポータル・溶岩・炎など）は、
  アトラスではコマが混ざっているので、いちばん近いコマの場所で見つけます。アニメーションする水の位置は、水の描画から覚えます
- ゲームは遠くの水を不透明な地形と一緒に描くので、その水の三角形を分けて、パックの水のプログラム（`gbuffers_water`）で描き直します
- ゲームは雲を半透明の地形より前に描きますが、Java 版と同じく `depthtex1`（半透明より前の深度）には雲を入れません
- 木の葉の色（ゲームでは頂点の色が色マップの位置）、羊の毛の色やエンティティの重ねたテクスチャ（`USE_COLOR_MASK` / `USE_MULTITEXTURE`）は、
  ゲームのシェーダーと同じ計算をしてからパックに渡します。手に持ったアイテム（色だけのボクセル）も正しい色になります
- 雨（`rainStrength` / `wetness`。ゲームの雨の描画から）、水中・溶岩の中（`isEyeInWater`）、手に持った光るブロック
  （`heldItemId` / `heldBlockLightValue`。明るさはゲームのブロックの明るさの表から。Mod のブロックも含みます）をパックに渡します。
  パック自身で手の明かりを計算しないもの（KUDA など、`shaders.properties` の `dynamicHandLight`）は、OptiFine のダイナミックライトと
  同じように、光るブロックを持つとカメラの近くのブロックの明るさ（`gl_MultiTexCoord1`）を上げます
- エンティティ（動物・プレイヤーなど）もパックの影マップに描くので、シェーダーの影を落とします（バニラの足元の丸い影は描きません）。
  カーソルが当たっているブロックの枠・明るい表示は、ゲームと同じ描き方で描きます
- 穴の開いたテクスチャ（葉・草・羊の顔・エンダーマンの目など）は、ゲームのシェーダーと同じ条件で透明にします
- 頂点の色だけで加算で描くもの（雷、Mod の光のビーム：CustomStevePE のスポットライトなど）は、パックの処理が終わった絵に
  あとから加算します（G バッファに書かず、影のあるパックではそのままだと描かれないため）。ワールドの深度（depthtex0）より
  奥の部分は隠れます
- エンチャントの光沢（グリント）：ゲームはアイテムと光沢を 1 回で描きますが、Java 版と同じく、アイテムをふつうに描いたあと
  `gbuffers_armor_glint` で光沢のテクスチャを重ねます（ゲームと同じ 2 枚の層の動き、加算の合成）
- 2 ブロックの高さの草・花（ラージファーン、ライラックなど）は上下とも揺れます
- パックの `shaders.properties` の `program.*.enabled`・`texture.*`（独自テクスチャ）・`clouds=off`（ゲームの雲を描かない）・
  `sun=false` / `moon=false`（ゲームの太陽 / 月を描かない）・`oldLighting`（`false`: ゲームが地形の側面を暗くした分を戻してパックに渡す）と、
  シェーダー内の `const`（影の解像度・距離、バッファの形式、`*Clear`、`*MipmapEnabled` など）を読みます。
  ネザー（カメラのエンティティのディメンションで判断）では `world-1` フォルダのプログラムを使います

制限：

- ノーマルマップ・スペキュラーマップ（リソースパック）は使いません
- OpenGL 4.5 の機能（`glGetNamedBufferSubData` など）が無いドライバーでは、シェーダーは使われません（ログに出ます）

### ビデオ設定（OptiFine 風）

「設定 → ビデオ」に、OptiFine のビデオ設定と同じ項目を追加しています（ゲームの言語に合わせて英語 / 日本語で表示。
「言語」で切り替えると、設定画面を閉じなくてもすぐに切り替わります）。
値は `optionsof.txt` に保存され、変えるとすぐに反映されます（スムースライティングと樹は、ワールドのチャンクを作り直して反映します）。

- **シェーダーの詳細設定**（パックの一覧の下）：アンチエイリアス・法線マップ・鏡面反射マップ・描画の品質・陰影の品質・手部被写界深度・
  古い手持ち光源・古い照明効果、**シェーダーのオプション設定...**
- **ビデオ設定**：スムースライティング・スムースライティングの程度・明るさ（ゲームの「明るさ」をここに移動）・臨場感ある光源・
  細部の設定...・アニメーションの設定...・最大フレームレート・画面の揺れ（ゲームの項目を移動）・VBO の使用・攻撃力変動の表示・
  臨場感ある視野角・品質の設定...・パフォーマンスの設定...・その他の設定...
- 「...」のボタンは OptiFine と同じ画面（土ブロックの背景、2 列のボタン「項目: 値」、クリックで次の値、下に「完了」）を開きます。
  ボタンはゲームの `textures/gui/gui.png` の旧来のボタンです
- **シェーダーのオプション設定...**：パックのソースの `#define`（オン / オフ、`// [値 ...]` の選択肢）と `const`（`// [値 ...]`）を
  オプションとして読み、`shaders.properties` の `screen` / `screen.<名前>`（`[名前]` = 下の画面、`<empty>`、`<profile>`、`*`）の並びで表示します
  （無いパックは全部のオプション）。名前はパックの `lang/<言語>.lang`。プロファイル（`profile.<名前>`）の切り替えと「リセット」もあります。
  「完了」で閉じると保存し、パックをその値で読み込み直します

効くもの：

| 項目 | 内容 |
|---|---|
| アンチエイリアス | FXAA 2x / 4x（シェーダーパックの最後に FXAA をかける） |
| 描画の品質 / 陰影の品質 | G バッファ / 影マップの解像度を 0.5〜2 倍（`MC_RENDER_QUALITY` / `MC_SHADOW_QUALITY` も） |
| 手部被写界深度 | 手の深度の範囲（`MC_HAND_DEPTH`） |
| 古い照明効果 | デフォルト = パックの `oldLighting`。オフ = ゲームが地形の側面を暗くした分を戻してパックに渡す |
| スムースライティング / 程度 | ゲームのアンビエントオクルージョン（隅の暗さ）を弱める・なくす（オフ = 面の明るさも一様）。変えるとチャンクを作り直します |
| 樹 | 処理優先 = 不透明な葉、描画優先 / スマート = 透明な葉（ゲームの「透明な葉」の値。デフォルト = ゲームのまま）。チャンクを作り直します |
| 臨場感ある視野角 | オフでダッシュ・飛行などによる視野角の変化をなくす |
| エンティティの影 | オフでエンティティの足元の丸い影を描かない |
| パーティクル系（レッドストーン・爆発・松明やかまど・煙・奈落・水中・雨の水しぶき・ポータル・ポーション・水/溶岩の滴り） | オフでその種類のパーティクルを出さない。パーティクルの表示：少し = 半分、最小 = ブロックの破片だけ |
| 臨場感ある光源 | 光るブロックを持つと周りが明るくなる（シェーダーなしでも。オフで無効） |
| 最大フレームレート | 垂直同期（= `controls.ini` の `max_fps`）/ 30〜240fps / 無制限 |
| 雲・空・星・太陽と月・雨と雪 | オフで描かない（雲の高さ：雲を上に移動） |
| 霧の種類 / 霧の距離 | オフで霧なし。霧の距離 0.2〜0.6 で手前から霧（0.8 = ゲームの既定。水中・溶岩の中は変えません） |
| 水・溶岩・炎・ネザーゲート・地形アニメーション | オフでそのテクスチャのアニメーションを止める（`flipbook_textures.json` の各コマの描画を止める） |
| ミップマップレベル / 種類・異方性フィルタリング | ブロックのテクスチャの縮小表示（既定 = ゲームの設定：3 段・線形） |
| FPSを表示 | ウィンドウのタイトルに fps |
| 天候 | オフで雨・雪を描かない（パックの `rainStrength` も 0） |
| クリエイティブの時刻 | 昼のみ / 夜のみ（空・太陽と月・明るさ。OptiFine と違い、サバイバルでも効きます） |
| フルスクリーン | フルスクリーン切り替え（F11 と同じ） |
| ビデオ設定を初期化する... | 全部を既定に戻す（確認画面あり） |

次の項目は灰色（押せない）で表示しています。
- MCPE 0.16 に当てはまる機能が無いもの：法線マップ・鏡面反射マップ（リソースパックの画像を読まない）・古い手持ち光源（オフハンドが無い）・
  VBO の使用・攻撃力変動の表示・マント・半透明のブロック・視界端の影・代替ブロック・花火のパーティクル・テクスチャアニメーション・
  スマートアニメーション、品質の設定のカスタム系、パフォーマンスの設定の全部、その他の設定のラグメーター・デバッグプロファイラ・
  高度なツールチップ・Fullscreen Mode・スクリーンショットのサイズ・OpenGLエラーの表示
- ゲームの改造が必要でまだ作っていないもの：持ち替え時アイテム名表示・落ちているアイテムの表示・湿地帯色・バイオームの重なり度合・
  より良い芝生 / より良い雪・アンチエイリアス（MSAA）・オートセーブ

## Mod の作り方

Mod はゲームと同じ形式（arm64 の Mach-O dylib）のプログラムで、`mods\` フォルダに置くとゲームと一緒に読み込まれます。
`__attribute__((constructor))` を付けた関数がゲームの初期化より先に実行され、ゲームと同じ関数（libc、libc++、
Foundation / Objective-C ランタイム、ゲーム自身の関数）と、エミュレータの Mod 用関数（`mod-template\include\emu_mod.h`：
ログ出力 `emu_log`、関数フック `emu_hook`、`emu_game_base`、`emu_set_title`、画像の選択 `emu_pick_media_begin` /
`emu_pick_image_poll` / `emu_pick_image_take` / `emu_pick_image_cancel`（PC ではファイル選択画面、iPhone 接続中は
iPhone の写真・ファイル選択。PNG / JPEG / BMP / GIF のファイルの中身をそのまま受け取ります）、MMD モデルの選択
`emu_pick_model_begin`（PC で .pmx / .pmd を選ぶとフォルダごと ZIP にまとめて渡し、.zip はそのまま渡します。iPhone 接続中は
ファイルアプリで選んだ .zip などをそのまま渡します。受け取りは画像と同じ `emu_pick_image_poll` / `emu_pick_image_take`）、
音声ファイル（.mp3 / .ogg / .wav）の選択 `emu_pick_sound_begin`、複数の音声ファイルの選択 `emu_pick_sounds_begin`（選んだファイルを
いつも ZIP にまとめて渡します。iPhone でも複数選択して、ページ側で同じ形の ZIP にします）、音声の再生 `emu_sound_load` / `emu_sound_play` /
`emu_sound_play_ex`（途中から・速さを変えて再生）/ `emu_sound_set_volume`（再生中の音量）/ `emu_sound_length` / `emu_sound_stop` /
`emu_sound_playing` / `emu_sound_free`（MP3 / Ogg Vorbis / WAV をエミュレータ側でデコードし、ゲームの音声に混ぜて PC と iPhone に出します）、
MMD モーション（.vmd）の選択 `emu_pick_motion_begin`、テクスチャのフォルダの選択 `emu_pick_textures_begin`（PC のみ。フォルダと
そのサブフォルダの画像を ZIP にまとめて渡します。画像がなければ空の ZIP、iPhone 接続中はすぐにキャンセル扱い）、選んだファイルの名前 `emu_pick_name`、キーの状態 `emu_key_down`、
タッチ操作の画面の左上に出すボタン `emu_overlay_button` / `emu_overlay_taps`（F1・F2・F3・F5・C と同じゲームのタッチボタンとして、ゲームが描きます）、
Mod 独自の入力欄を iPhone のキーボードで入力させる `emu_text_input` / `emu_text_input_poll`（iPhone の画面の上に入力欄を出し、打った文字を
ゲームではなく Mod に渡します。PC のキー入力はそのままゲームに届きます）、スキンメッシュ（MMD モデルなど）の
スキニング `emu_skin`、描く三角形の選別（裏面の除外・両面の表裏の選択）`emu_cull_triangles`、ゲームの頂点形式での書き込み
`emu_pack_vertices` とインデックスの書き込み `emu_pack_indices`（毎フレーム数万〜十数万頂点を処理するループを、エミュレートされた
ARM のコードではなくエミュレータ側のネイティブコードで、大きいものは複数のスレッドで実行します。古いエミュレータにはないので、
Mod 側は `dlsym` で探し、なければ自前のループを使ってください））、シェーダーパックの影の落とし方の指定 `emu_shadow_cast`
（続くエンティティの描画を「影を落とさずに描く」「影マップにだけ描く（影だけを落とす）」にします。見た目と影で形を変えたいときに使います）を使えます。

### Visual Studio のプロジェクト

**`mod-template\` フォルダをコピーして使うのが一番簡単です**（Visual Studio の「ローカル フォルダーを開く」で開き、
構成「MCPE mod (arm64, Release)」を選んで「すべてビルド」。できた `example_mod.dylib` は自動で `mods\` にコピーされます）。

Visual Studio の「新しいプロジェクトの作成」から作る場合は、テンプレート **「CMake プロジェクト」**（C++ / Windows・Linux、
英語版では "CMake Project"）を選んでください。作成後、`mod-template\` の `CMakeLists.txt`・`CMakePresets.json`・`cmake\`・
`include\`・`src\` で置き換えます（Visual Studio が作った `CMakePresets.json` は削除）。

- 「コンソール アプリ」「ダイナミック リンク ライブラリ (DLL)」などの MSVC のテンプレートは使えません。
  これらは Windows（x64）のプログラムを作りますが、Mod はゲーム内（arm64 の JIT 上）で動くため、
  `cmake\zig-arm64-ios.cmake` のツールチェーン（エミュレータのゲスト用ライブラリと同じ zig 付属の clang）でビルドする必要があります
- 必要なのは Python と `py -m pip install ziglang` だけです（エミュレータのビルドで入っていればそのまま使えます）
- C++ の標準ライブラリはエミュレータの libc++（ゲームと同じ ABI）を使います。`std::string` などはそのまま使えます
- Mod はゲーム内で JIT 実行されるため、Visual Studio のブレークポイントは効きません。`emu_log` / `EMU_LOGF` で `emulator.log` に出力して確認してください
- ゲームの関数のアドレスは、逆アセンブラで `minecraftpe`（ベースアドレス 0x100000000）を開いて調べます（`emu_hook` の制限は `emu_mod.h` を参照）

## デバッグ用環境変数

| 変数 | 内容 |
|---|---|
| `EMU_WINDOW_SIZE=1600x900` | ウィンドウサイズ（ピクセル） |
| `EMU_SCREENSHOT=<dir>` / `EMU_SCREENSHOT_EVERY=<秒>` / `EMU_SCREENSHOT_FROM=<秒>` | フレームを BMP で保存（FROM: 起動から何秒後に撮り始めるか） |
| `EMU_RECORD=<file.mp4>` / `EMU_RECORD_FROM=<秒>` / `EMU_RECORD_SECONDS=<秒>` / `EMU_RECORD_FPS=<fps>` / `EMU_RECORD_WIDTH=<px>` | 画面を動画（H.264 の mp4）で録画（FROM: 起動から何秒後に始めるか、既定 0。SECONDS: 長さ、既定 20。FPS: 既定 30。WIDTH: 幅、既定 1280、0 で元の大きさ）。ffmpeg が必要です（PATH から、または `EMU_FFMPEG=<ffmpeg.exe のパス>`）。エンコードは別スレッドで、追いつかないフレームは捨てます。動画の時間はゲームの時間と同じです（遅いフレームは繰り返し） |
| `EMU_AUTOTAP="25:640,370;90:key=E;92:keydown=W;94:keyup=W;95:mouse=100,0;96:mbutton=1,1;97:down=300,200;97.5:pos=400,200;98:up=400,200;99:type=/;100:touchdown=718,21;101:touchup=718,21"` | 指定秒にタップ / キー / マウス入力（自動テスト用。`down` / `pos` / `up` はその位置で左ボタンを押す / ポインタを動かす / 離す：ドラッグ。`type` はキーボードと同じく、キーを押す・文字・キーを離すの順で 1 文字入力。`touchdown` / `touchup` はその位置に指を置く / 離す：長押しのタッチ） |
| `EMU_NET_PORT_OFFSET=<n>` | ゲームが使うポート（19132 / 19133）を n だけずらします（同じ PC でエミュレータを 2 つ起動して、片方からもう片方の LAN ゲームに参加するテスト用） |
| `EMU_WATCHDOG=<秒>` | 定期的に全ゲストスレッドのレジスタ/バックトレースを出力 |
| `EMU_TRACE_EXCEPTIONS=1` | ホスト側の first-chance 例外と直前の GL 呼び出しを出力 |
| `EMU_LOOP_STATS=1` | メインループ/描画回数の統計 |
| `EMU_NO_AUDIO=1` | 音声を無効化 |
| `EMU_NO_MOUSELOOK=1` | ワールド内でもマウスを固定しない（マウスでの視点操作は無効になります） |
| `EMU_NO_GAME_KEYS=1` | キーをゲームに渡さない |
| `EMU_TOUCH_MENUS=1` | 画面表示中のマウスをタッチとして扱う（以前の動作） |
| `EMU_SHOW_FPS=1` | タイトルバーにフレームレートを表示（`-v` ではログにも出力） |
| `EMU_ACCURATE_FP=1` | JIT の浮動小数点の高速化（NaN・FPCR の厳密な再現の省略）を無効化 |
| `EMU_PROFILE=<秒>` | サンプリングプロファイラ。指定秒ごとにスレッド別の内訳（ゲームのコード / JIT コンパイラ / HLE / OS）、時間のかかった HLE 関数、50ms を超えたフレームを `emulator.log` に出力 |
| `EMU_NCPU=<数>` | ゲームに見せる CPU 数（地形生成などのワーカースレッド数。既定は論理 CPU 数の半分、2〜8） |
| `EMU_OFFLINE=1` | ネットワークに接続していないことにする（LAN マルチプレイも無効） |
| `EMU_NO_IFADDRS=1` | ゲームにネットワークアダプターの一覧を見せない（LAN の問題の切り分け用） |
| `EMU_TRACE_KEYCHAIN=1` | キーチェーン（端末 ID などの保存）へのアクセスをログに出力 |

## 既知の制限

- 起動やワールドの読み込み、初めて開く画面では、ゲームのコードを初めて JIT コンパイルするため一時的に止まることがあります
- Xbox Live サインイン、Realms、ストア（スキンパックの購入を含む）は使えません。自分で用意したスキン画像は使えます（「スキンの変更」を参照）
- 稀にタイミング依存のクラッシュが起きることがあります（`emulator.log` に状態が出ます）
