# ビルド

Recubin の本体ビルド、起動、Studio 配布は xmake で行う。対象は Windows x64。依存の取得と構築は xmake 本体ではなく、先に Lua スクリプトで行う。

コマンドはリポジトリ直下で実行する。

## 初回

```text
xmake lua tools/setup-gpu.lua
xmake lua setup.lua Release
xmake f -m release
xmake
```

GPU 依存が無いと、ビルドは `xmake lua tools/setup-gpu.lua` を要求する。依存キャッシュが無い、または `setup.lua` が変わっていると、`Run xmake lua setup.lua ... first` で止まる。

## 準備

| コマンド | 内容 |
|---|---|
| `xmake lua tools/setup-gpu.lua` | SDL3、DXC、glslang を `lib/gpu/windows/x64` へ用意する |
| `xmake lua setup.lua Release` | Box3D、Luau、yaml-cpp、Luar などを `lib/windows/x64/msvc/Release` へ用意する |
| `xmake lua setup.lua Debug` | 同じ依存を Debug 用に用意する |
| `xmake f -m release` | Release 構成にする |
| `xmake f -m debug` | Debug 構成にする |
| `xmake f -m release --depdir=lib` | 依存ディレクトリを指定する。既定は `lib` |
| `xmake f -m release --enable-crash-test=y` | Studio を crash-test 出力へ切り替える |

## ビルド

| コマンド | 内容 |
|---|---|
| `xmake` | 既定ターゲットをまとめてビルドする |
| `xmake build Recubin` | Studio |
| `xmake build RecubinEngine` | ゲーム実行ファイル |
| `xmake build RecubinTest` | 回帰テスト |
| `xmake build RecubinRuntime` | 埋め込み用静的ライブラリ |
| `xmake build launcher` | Windows ランチャー |
| `xmake build Watcher` | Windows Watcher |
| `xmake build Recubin RecubinEngine RecubinTest` | よく使う 3 つだけビルドする |
| `xmake -r` | 再ビルドする |
| `xmake clean` | ビルド成果物を消す |

出力先は `build/windows/x64/release/` または `build/windows/x64/debug/`。

`xmake` の既定ターゲットには、上記のほか `RecubinCore` と Process 用の probe / fixture も含まれる。

## 既定ではビルドされないターゲット

| コマンド | 内容 |
|---|---|
| `xmake build RecubinGpuSmoke` | GPU smoke 実行ファイル |
| `xmake build RecubinPostEffectSpirvCheck` | PostEffect の SPIR-V 検査 |
| `xmake build RecubinPostEffectGlslCheck` | PostEffect の GLSL 検査 |
| `xmake build RecubinRuntimeCheck` | Runtime 検査 |
| `xmake build SdlSpirvToMsl` | SPIR-V から MSL への変換ツール |
| `xmake build RecubinSpirvCross` | SPIRV-Cross 静的ライブラリ |

## 起動と配布

Studio のビルド時と配布パッケージ作成時には、リポジトリ直下の
`imgui.ini` を実行ファイルの隣へコピーする。Studio は出力先のレイアウトを使用する。
既定のレイアウトを更新するときは、Studio が保存した出力先のファイルを確認してから
リポジトリ直下の `imgui.ini` に反映する。

| コマンド | 内容 |
|---|---|
| `xmake run Recubin` | Studio を起動する |
| `xmake run RecubinEngine -- --gpu-driver direct3d12 --scene assets/scenes/test_scene.yaml` | Engine をシーン指定で起動する |
| `xmake run RecubinTest -- --list-regressions` | テスト実行ファイルへ引数を渡す |
| `xmake lua tools/package.lua Release` | Studio 配布物を `dist/RecubinStudio` と日付付き ZIP に作る |
| `xmake lua tools/package.lua Release <output-root>` | 配布先を指定する。事前に対象構成のビルドが必要 |

`tools/generate_sdl_gpu_shaders.lua` はビルド時に xmake が呼ぶ内部スクリプトであり、手で打つコマンドではない。
