#include <Core/SdlHighlight.hpp>

#include <Core/HighlightTargets.hpp>
#include <Instances/BaseCube.hpp>
#include <Instances/Highlight.hpp>
#include <Instances/Instance.hpp>
#include <Instances/Workspace.hpp>
#include <Util/Logger.hpp>

void collectSdlHighlightDraws(Workspace& workspace, std::vector<SdlHighlightDraw>& out) {
    out.clear();
    for (Highlight* highlight : workspace.getRenderHighlights()) {
        if (!highlight) {
            RCBN_WARN("Workspace contains a null Highlight render entry");
            continue;
        }
        if (!highlight->Enabled) {
            continue;
        }
        auto parent = highlight->Parent.lock();
        if (!parent) {
            RCBN_WARN("Highlight '" << highlight->getFullPath()
                      << "' has no live parent target");
            continue;
        }
        std::vector<BaseCube*> targets;
        collectHighlightTargets(parent.get(), targets);
        for (BaseCube* target : targets) {
            if (!target) {
                RCBN_WARN("Highlight '" << highlight->getFullPath()
                          << "' collected a null target");
                continue;
            }
            SdlHighlightDraw& draw = out.emplace_back();
            draw.target = target;
            draw.model = target->getWorldCFrame().toMatrix4() *
                         Matrix4::Scale(target->Size.x, target->Size.y, target->Size.z);
            draw.fillColor = highlight->FillColor;
            draw.outlineColor = highlight->OutlineColor;
            draw.outlineThickness = highlight->OutlineThickness;
        }
    }
}
