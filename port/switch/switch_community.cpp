// The Android port's achievements and the PT-BR subtitle overlay are host-side extras that the Switch build does not
// carry yet. hooks.cpp calls into both, so this file keeps the hooks' behaviour neutral: no toast, no database walk,
// no subtitle replacement. Nothing here touches the guest's memory.
#include <cstdint>

#include "achievements.h"
#include "ptbr_loc.h"

namespace achievements {

void OnDataBaseConstructed(uint32_t) {}
void OnDataBaseDestroyed(uint32_t) {}

void Load() {}
void Save() {}
void ResetProgress() {}
void Poll() {}

void DrawToast(float, float) {}
void DrawTab() {}

int UnlockedCount() { return 0; }
int TotalCount() { return 0; }
int EarnedPoints() { return 0; }
int TotalPoints() { return 0; }

}  // namespace achievements

namespace ptbr_loc {

void Load() {}
void ReloadExternal() {}

uint32_t TranslateTextBible(uint8_t*, uint32_t, uint32_t) { return 0; }

void OnSubtitleActivated(uint32_t) {}
void OnSubtitleDeactivated() {}

void DrawSubtitleOverlay(float, float) {}

int BuiltinCount() { return 0; }
int ExternalCount() { return 0; }
int CapturedCount() { return 0; }

}  // namespace ptbr_loc
