#pragma once
#include "assets/native_startup.h"

namespace scr::replay {
// The draft contains only authored adjustments. All geometry comes from the
// user's validated pack and is changed only in this direct Practice world.
runtime::NativeStartupData loadLittleRampDraft(const std::filesystem::path& pack,
                                              const std::filesystem::path& draft);
}
