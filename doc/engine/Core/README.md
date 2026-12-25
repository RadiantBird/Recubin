# Core

エンジンコアシステム群。Windows の Studio と Engine は SDL3 GPU の描画・入力経路を共有する。

| クラス | ファイル | 概要 |
|---|---|---|
| Physics | app/include/Core/Physics.hpp | Box3D 物理シミュレーション |
| SdlGpuWindow | app/include/Core/SdlGpuWindow.hpp | SDL GPU デバイスとフレーム管理 |
| SdlLiveScene | app/include/Core/SdlScenePreview.hpp | Workspace の同期と共通シーン描画 |
| SdlBasicRenderer | app/include/Core/SdlBasicRenderer.hpp | 3D 描画、影、空、天体、ハイライト |
| SdlStudioViewportRenderer | app/include/Core/SdlStudioViewportRenderer.hpp | Studio ビューポート描画 |
| SdlPostEffects | app/include/Core/SdlPostEffects.hpp | 組み込み・カスタムポストエフェクト |
| SDLInputBackend | app/include/Core/SDLInputBackend.hpp | SDL 入力イベントの変換 |
| LuauEngine | app/include/Core/LuauEngine.hpp | Luau スクリプティングランタイム |
| AudioService | app/include/Core/AudioService.hpp | miniaudio 空間オーディオ |
| SceneLoader | app/include/Core/SceneLoader.hpp | YAML シーンデシリアライズ |
| SceneRuntime | app/include/Core/SceneRuntime.hpp | シーンロードと起動手順 |
| TerrainStreamer | app/include/Core/TerrainStreamer.hpp | 地形チャンクの非同期ストリーミング |
| Packager | app/include/Core/Packager.hpp | 配布パッケージの書き出し |

詳細な描画経路は Rendering.md と Renderer.md を参照する。
