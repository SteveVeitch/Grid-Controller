// Story 41 (Epic 3 P1): the spike exe entry (only built with GC_HOST_SPIKE=ON).

#include "Win32Host.h"

int main (int argc, char** argv)
{
    return gc::shell::windows::runHostSpike (argc, argv);
}
