# Packager

`include/Core/Packager.hpp`

ゲームを配布用パッケージとして書き出す静的パッケージャ。シーン YAML を解析してアセット参照を収集し、コピー・Luau スクリプトのバイトコード事前コンパイル・パス書き換え・ゲームランタイムの同梱までを一括で行う。

## 構造体

```cpp
struct Config {
    std::string gameName;
    std::string outputDir;
    std::string scenePath;
    std::string engineExePath;
};
```

`Config` の文字列値（ゲーム名、出力先、シーンパス、実行ファイルパス）は UTF-8 とする。
Windowsでも日本語を含む `gameName`／`outputDir` をそのままパッケージ名と出力先に使用できる。
パッケージ内の `RecubinEngine.exe` は、起動時に隣接する `startup.yaml` がある場合、そのフォルダを
基準の作業ディレクトリとしてから設定を読み込む（`--scene` を明示した起動では変更しない）。

## メソッド

| メソッド | 説明 |
|---|---|
| `package(cfg, log)` | 静的関数。`cfg` に従ってパッケージを生成し、進捗を `log` コールバックへ逐次通知する。成功時 `true` |

## 出力形式

Windowsでは従来どおり、`{outputDir}/{gameName}` のフォルダを出力する。フォルダ直下に
`RecubinEngine.exe`、SDL GPU実行に必要な`SDL3.dll`、`glslang.dll`、
`glslang-default-resource-limits.dll`、`dxcompiler.dll`、`dxil.dll`、
`luar_compiler.dll`、任意の`launcher.exe`、`startup.yaml`、`README.txt`、
`assets/`、`shaders/`を配置する。`RecubinEngine.exe`がエディターの隣にない場合は、
エディターを代わりに同梱せずパッケージを失敗させる。
これらのDLLはエディター実行ファイルの隣から検証・コピーし、`luar_compiler.dll`だけは
ビルド出力の`dlls/`サブディレクトリから取得する。必須DLLが欠落またはコピーに失敗した
場合は、ビルド環境のPATHへフォールバックせず、理由をログへ出してパッケージを失敗させる。

`assets/fonts/`はシーンからの参照有無にかかわらず、エンジン標準のランタイムリソースとして
必ず同梱する。これにより、TextLabel／TextButtonの字形と文字幅、BillboardGui内での縮小結果が
エディターとランタイムで一致する。必須の`DotGothic16-Regular.ttf`が見つからない場合は、
異なるフォントへ暗黙にフォールバックせずパッケージを失敗させる。

macOSでは標準App Bundleとして `{outputDir}/{gameName}.app` を出力する。

```text
{gameName}.app/
└─ Contents/
   ├─ Info.plist
   ├─ MacOS/
   │  └─ RecubinEngine
   └─ Resources/
      ├─ startup.yaml
      ├─ README.txt
      ├─ shaders/
      └─ assets/
```

macOSでも、同梱する実行ファイルはエディターではなく、エディターの隣にある
`RecubinEngine`です。`launcher.exe`やDLLはApp Bundleへコピーしません。
Finderからは`{gameName}.app`をダブルクリックして起動できます。ランタイムは実行ファイルの
位置から`Contents/Resources`を検出して作業ディレクトリにするため、通常の相対パス
（`assets/...`、`shaders/...`）をそのまま使用します。
すべてのファイルを配置した後、macOS標準の`codesign --sign -`でBundle全体へad-hoc署名を
付与し、厳格検証も行う。これにより実行ファイルだけに残る署名とBundleのResourcesの不整合を
防ぎ、FinderがApp Bundleを正しく認識できるようにする。Developer ID署名や公証は含まれないため、
インターネット配布時のGatekeeper警告を解消するには別途署名・公証が必要となる。

シーンのルート直下にある最初の`AppImage`の`IconPath`が指定されている場合、Recubin内蔵の
ICNS writerが画像を読み込み、縦横比を維持したRGBA PNGエントリを生成して
`Contents/Resources/AppIcon.icns`へ直接書き込みます。`sips`、`iconutil`、Homebrew、Xcode、
Command Line Toolsなどの外部ツールは使用しません。画像の読み込み、PNG生成、ICNS書き込み、
または検証に失敗した場合は原因をログへ出してパッケージを失敗させます。`AppImage`がない場合は
`Info.plist`へカスタムアイコンを設定せず、macOS標準アイコンを使用します。`IconPath`の元画像
自体は従来どおり`Resources/assets/...`へコピーされます。

## パッケージングフロー

```
Packager::package(cfg, log)
  0. `RCBN_ENABLE_PROCESS`（既定0）が無効で Scene に Process がある場合は失敗する。Process と SDK は 1.0 の必須機能ではない
  1. 出力先（Windowsはフォルダ、macOSはApp BundleのContents/Resources）に assets/{image,sound,scripts,scenes} を作成
  2. assets/fonts/ と shaders/*.glsl をコピー（Renderer が相対パスで探すため）
  3. scenePath の YAML をパース
  4. ContentPath / Texture / FacePath / MeshFile / IconPath / FragmentShaderFile / SkyboxPaths と Terrain の DataPath を再帰的に収集
  5. 収集したファイルごとに:
       .luau/.lua → luau_compile() で .luauc にインプロセス変換（失敗時はソースをコピー）
       .luar      → LuarCompiler で Luau に変換（!include 展開済み）してから .luauc に変換（失敗時はソースをコピー）
       それ以外   → 相対パスはパッケージ内で保持し、再配置が必要な参照は依存種別や拡張子で振り分けてコピー
  6. YAML 内の旧パスを新しい相対パスへ書き換えて assets/scenes/{gameName}.rcbn に出力
  7. エディターの隣にあるRecubinEngine（Windowsは.exe）とWindowsの必須ランタイムDLLをコピー。
     見つからない場合やコピーに失敗した場合は失敗（Windowsのみlauncher.exeと同ディレクトリの全DLLもコピー）
  8. startup.yaml（GameName / StartScene）と README.txt を出力。open、write、flush、close のいずれかに失敗した場合は対象パスをログへ出してパッケージを失敗させる
  9. macOSではInfo.plistを生成し、ルートAppImageがあれば内蔵writerでAppIcon.icnsを生成
 10. macOSでは完成したApp Bundle全体をad-hoc署名し、厳格検証する
```

明示参照ファイルと Terrain の `DataPath` をコピーする際、パス要素に `.autosave` を含む参照は
エディター専用データとして除外する。Terrain の再帰コピーでも `.autosave` ディレクトリ以下を
ディレクトリ単位でスキップし、除外した参照またはディレクトリごとに `WARN` をログへ出力する。
パッケージの `startup.yaml` に書き込む `StartScene` も `assets/scenes/{gameName}.rcbn` を指す。

`FragmentShaderFile` は拡張子にかかわらず必須のシェーダー参照として扱う。
絶対パスやパッケージ外へ出る相対パスの再配置先は `assets/effects/` とする。
空でない参照のファイルが存在しない場合やコピーに失敗した場合は、対象パスを報告してパッケージを失敗させる。
必須の参照が `.autosave` を指す場合も失敗させる。同じ元パスが異なる依存種別で使われる場合は、
シェーダー参照とその他の参照をそれぞれの規則で配置し、個別に書き換える。

## 依存関係

- Luau コンパイラ（`luau_compile`, `include/luau/luacode.h`）
- yaml-cpp
- `std::filesystem`

## 使われる場所

- エディターのパッケージング機能（ビルド/エクスポート UI）から `Packager::package()` が呼ばれる
PostEffect の `FragmentShaderFile` はシーン参照アセットとして収集・コピーされ、パッケージ内の相対パスへ書き換えられる。
