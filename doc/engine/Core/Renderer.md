# SDL GPU レンダラー

旧 Renderer クラスの設計文書は廃止し、現在の描画責務は SDL GPU の専用クラスへ分割されている。

## 主要クラス

| クラス | 役割 |
|---|---|
| SdlGpuWindow | SDL GPU デバイス、ウィンドウ、フレームのライフサイクル |
| SdlBasicRenderer | 3D メッシュ、マテリアル、影、Skybox、天体、選択表示 |
| SdlLiveScene | Workspace の同期、描画リスト、Terrain と SurfaceMark の統合 |
| SdlStudioViewportRenderer | Studio の ViewportSceneRenderer 実装 |
| SdlSurfaceGuiRenderer | SurfaceGui のベイクと SDL GPU テクスチャ管理 |
| SdlPostEffects | 組み込みまたはカスタム GLSL のポストエフェクト |
| SDLInputBackend | SDL イベントからエンジン入力への変換 |

## 描画フロー

SdlLiveScene::sync が Workspace の変更を GPU キャッシュへ反映し、SdlLiveScene::draw が通常描画を記録する。SdlBasicRenderer は必要なサイズのカラーバッファ、深度バッファ、影用ターゲット、選択マスクを確保する。

通常描画にはプリミティブ、GLB MeshCube、Terrain、面の Decal と Texture、SurfaceGui、Skybox、太陽と月、雲、粒子、SurfaceMark が含まれる。透明描画は深度と描画順を考慮して記録する。

選択表示は可視ジオメトリをマスクへ描画し、アウトラインまたは塗りつぶしを後段で合成する。地形ブラシのガイドとリボンも SDL GPU の補助パスとして記録する。

Studio は各 ViewportPanel に SdlLiveScene を割り当て、同じ GPU デバイス上で描画する。Engine のゲーム画面も同じ SdlLiveScene と GUI リソースを使用するため、シーンの描画実装は共有される。

## GUI と画像

ScreenGui、WorldGui、ゲーム GUI は SDL3 ImGui バックエンドで描画する。SurfaceGui は CPU 側の描画結果を SDL GPU テクスチャへベイクし、Cube の面へ合成する。画像アセットはパスとファイル状態を基準にキャッシュし、差し替え後は再アップロードする。

## ポストエフェクト

SdlPostEffects::apply は Workspace の PostEffect を ZIndex 順に処理する。組み込みエフェクトとカスタム GLSL は同じ ping-pong ターゲットを使用する。カスタム変換に失敗したときは直前の成功版を維持し、成功版がない初回エラーではパススルーを使用する。

## シェーダー形式

組み込みシェーダーは SDL GPU 用の SPIR-V、DXIL、MSL 出力を生成する。Windows の実行時ドライバーは Vulkan または Direct3D 12 を SDL に明示できる。Metal の実機検証と macOS 起動統合は後続工程である。
