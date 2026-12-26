// Story 45 (Epic 3 P3): small macros for the shared ui/fw framework.
#pragma once

#define GC_DECLARE_NON_COPYABLE(ClassName) \
    ClassName (const ClassName&) = delete; \
    ClassName& operator= (const ClassName&) = delete;
