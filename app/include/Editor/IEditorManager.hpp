#pragma once
class IEditorManager {
public:
    virtual ~IEditorManager() = default;

    // ImGui と SDL のフレーム間で共有するナビメッシュ待機モーダル。
    static void renderNavMeshBuildOverlay();
};
