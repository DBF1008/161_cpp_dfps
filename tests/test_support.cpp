/*
 * Test-only stub implementations for symbols required by InputListener tests.
 *
 * The test exercises InputListener's hot-plug logic (poll management,
 * pending queue flush, state convergence) without the full daemon stack.
 * Only the symbols actually referenced by the test code paths are defined here.
 */

#define UNIT_TEST

#include "platform/cobridge.h"
#include "platform/module_base.h"
#include "utils/time_counter.h"

#include <chrono>

// ---- ModuleBase (vtable anchor + ctor/dtor) ----

ModuleBase::ModuleBase() : disabled_(false) {}
ModuleBase::~ModuleBase() {}

// ---- InputListener::Start (vtable anchor — never called by tests) ----

class InputListener;
#include "modules/input_listener.h"

void InputListener::Start(void) {}

// ---- CoBridge (pub/sub no-op for tests) ----

CoBridge::CoBridge() {}

CoBridge *CoBridge::GetInstance(void) {
    static CoBridge instance;
    return &instance;
}

void CoBridge::Publish(const std::string &, const void *) const {}

void CoBridge::Subscribe(const std::string &, const SubscribeCallback &) {}

bool CoBridge::HasSubscriber(const std::string &) const { return false; }

// ---- TimeCounter ----

TimeCounter::TimeCounter() { Reset(); }

void TimeCounter::Reset(void) { start_ = GetNowTs(); }

// ---- GetNowTs ----

int64_t GetNowTs(void) {
    auto ns = std::chrono::steady_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::microseconds>(ns).count();
}
