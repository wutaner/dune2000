#pragma once

// The one release number of this port, shown after the original "V 1.06" (Text.UIB VersionNumber) in the
// main menu's TEXTBOX_R versionnumber. Bump only for a published release: SP2 after a GitHub release that
// collects bug fixes, SP1.1 for a small published fix. Local / family test builds keep the current number.
namespace d2k {
inline constexpr const char* kReleaseTag = "SP1";
}  // namespace d2k
