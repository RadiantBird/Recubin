#pragma once

class User;

// ImGui's SDL backend updates the OS cursor during NewFrame. Reapply capture,
// custom cursors, and the virtual rotation pointer at the end of the frame.
void applyFrameCursor(User& user, bool gameplayHovered);

// Keep ImGui hit-testing on the rotation anchor while the camera is locked.
// Call after the SDL ImGui backend NewFrame and before ImGui::NewFrame.
void pinImGuiMouseToRotationAnchor(const User& user);

// Draw the rotation-anchor virtual pointer while the camera is being rotated
// or MouseLock is active. Call inside an ImGui frame, before ImGui::Render().
void drawCameraRotationCursor(const User& user);
