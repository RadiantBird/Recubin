# SDL GPU レンダリング

Windows の Studio と Engine は SDL3 GPU を共通の描画バックエンドとして使用する。GPU デバイスとコマンドバッファは SdlGpuWindow が管理し、シーン描画は SdlLiveScene と SdlBasicRenderer が担当する。

## 主な構成

| ファイル | 役割 |
|---|---|
| app/include/Core/SdlGpuWindow.hpp | SDL GPU デバイス、ウィンドウ、フレーム取得と提出 |
| app/include/Core/SdlBasicRenderer.hpp | メッシュ、テクスチャ、深度、影、空、天体、ハイライトの描画 |
| app/include/Core/SdlScenePreview.hpp | SdlLiveScene と GPU キャプチャの共通経路 |
| app/include/Core/SdlStudioViewportRenderer.hpp | Studio の各ビューポートを ViewportSceneRenderer として接続 |
| app/include/Core/SdlSurfaceGuiRenderer.hpp | SurfaceGui の SDL GPU テクスチャ化 |
| app/include/Core/SdlPostEffects.hpp | 組み込みとカスタム GLSL のポストエフェクト合成 |
| app/include/Core/SDLInputBackend.hpp | SDL イベントをエンジン入力へ変換 |
| shaders/sdl_gpu/ | SDL GPU 用の HLSL シェーダーと GLSL 変換入力 |

## フレームの流れ

1. SdlGpuWindow::beginFrame で SDL GPU コマンドバッファを取得する。
2. SdlLiveScene::sync が Workspace のメッシュ、マテリアル、画像、Terrain の CPU ジオメトリを GPU キャッシュへ同期する。
3. SdlLiveScene::draw が通常描画、太陽のカスケード影、Skybox、天体、雲、粒子、SurfaceMark を共通の SDL GPU パスで記録する。
4. 必要に応じて drawOutline や Terrain ガイドを同じフレームへ記録する。
5. SdlPostEffects::apply が ZIndex 順の組み込みまたはカスタムエフェクトを ping-pong ターゲットへ合成する。
6. Studio は SdlStudioViewportRenderer を通してビューポートとゲーム GUI を描画し、Engine はゲーム GUI を同じ SDL GPU リソースへ記録する。
7. コマンドバッファを提出し、検証時は captureSdlFrameToPng で GPU 読み戻しを行う。

## 描画対象

- Cube、Cylinder、Sphere、TriangularPrism、Wedge は共通のプリミティブまたは MeshCube ジオメトリを使う。
- MeshCube の GLB マテリアルはベースカラー、粗さ、メタリック、法線画像を SDL GPU テクスチャとして扱う。
- Terrain は TerrainStreamer の CPU ジオメトリをチャンク単位で GPU メッシュへ更新する。
- SurfaceGui は SDL GPU テクスチャへベイクし、Cube の面へ合成する。
- ScreenGui、WorldGui、ゲーム GUI は SDL3 ImGui バックエンドで描画する。
- 選択表示は SDL GPU のマスクとアウトラインのパスを使う。

## テクスチャのサンプリング

見え方の契約は [仕様書](../spec.md) の「シーン用テクスチャ」節に従う。

- ファイル画像、GLB 埋め込み画像、Material マップ、Decal / Texture、SurfaceMark の投影画像はシーン用テクスチャである。1x1 までの mip を持ち、縮小は mip 間も含めた線形補間、拡大は線形補間、繰り返しは REPEAT とする。
- GUI ベイクと Viewport 表示は mip なし、線形補間、CLAMP とする。
- 影、SurfaceMark の投影深度、Canvas は mip なし、最近傍とする。

## シェーダーとポストエフェクト

組み込みシェーダーは SDL GPU の SPIR-V、DXIL、MSL 用出力を生成する。公開された PostEffect のカスタム GLSL は実行時に変換し、直前に成功したプログラムを保持する。初回変換に失敗した場合はパススルーを使用する。

ポストエフェクトは Workspace の PostEffect を ZIndex 順に処理する。カスタム GLSL と組み込みエフェクトは同じ合成経路を通り、画像の上下方向は SDL GPU のテクスチャ座標に合わせて補正する。

## 検証

Engine の --self-check と Studio の --ui-automation capture は GPU テクスチャを読み戻して PNG を生成する。Vulkan と Direct3D 12 を明示して同じシーンを描画し、色、上下方向、深度遮蔽、影、GUI を比較する。
