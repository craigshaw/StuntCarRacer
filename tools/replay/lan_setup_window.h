#pragma once
#include "session/lan_session.h"
#include "assets/native_startup.h"

namespace scr::runtime {
void reportLanSetup(const LanSession&);
void runLanSetupWindow(LanSession&,const NativeStartupData&);
} // namespace scr::runtime
