#pragma once
#include "ui_reader.h"
#include <stdint.h>

// ============================================================================
// Phase 7: Customize, Profile (183 Icons & Messages), Player/Character Records,
// Offline Rankings, Replays, Survival Results, and Full Online Screens.
// ============================================================================
void Phase7Reset();

// Returns true if this (nodeName, eventName) belonged to a Phase 7 screen and was handled.
bool Phase7OnGfxEvent(const char* nodeName, const char* eventName,
                      const GFxValue* pArgs, uint32_t numArgs);

// Captures real return values from ExternalInterface calls (via Hook 11 SetExtRetVal)
void Phase7OnExternalInterfaceResult(const char* methodName,
                                     const GFxValue* pArgs, uint32_t argCount,
                                     const GFxValue* pRetVal, const char* retStrUtf8);

// Periodic ~25ms tick (flushes debounced profile message & settled stats summaries)
void Phase7Tick();

// Called on F6: repeats active Phase 7 screen summary/context if a Phase 7 screen is open
bool Phase7SpeakCurrentContext();
void Phase7ClearContext();
