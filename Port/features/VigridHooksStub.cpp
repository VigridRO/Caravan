// CARAVAN_VIGRID_UI off (or the public fork without the private submodule):
// the Vigrid hooks do nothing. See VigridHooks.h.
#include "features/VigridHooks.h"

void VigridInit() {}
void VigridShutdown() {}
void VigridGameTick() {}
void VigridOnClientSend(const sockaddr_in*, int, const void*) {}
bool VigridSwallowKeyDown(std::uintptr_t, std::intptr_t) { return false; }
