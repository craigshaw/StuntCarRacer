#pragma once
#include "session/lan_session.h"

namespace scr::runtime {
void reportLanSetup(const LanSession&);
void runLanSetupWindow(LanSession&,const NativeMemory&);
} // namespace scr::runtime
