#pragma once

#include "screen_runtime.h"

void drawWelcomeGreeting(ScreenContext context, const String &name);
void drawHiGreeting(ScreenContext context, uint32_t elapsedMs, const String &name);
