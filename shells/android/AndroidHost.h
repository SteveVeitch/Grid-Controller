// Story 41 (Epic 3 P1): Android host-spike bridges called from SpikeUi.cpp.
// Only compiled when GC_HOST_SPIKE=1.

#pragma once

namespace gc::shell::android
{
void spikeConfigure (const char* benchMode, int frames);
void spikeOnDisplayChanged (int displayId, int widthPx, int heightPx, float density);
void spikeOnSafeAreaInsets (int bottomPx, float density);
void spikeOnMagnify (float focusXPhysical, float focusYPhysical, long long timeMs, float scaleFactor);
}
