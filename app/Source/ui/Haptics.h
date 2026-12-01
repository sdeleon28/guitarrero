#pragma once

#if defined (__APPLE__)
 #include <TargetConditionals.h>
#endif

/// A tap felt through the phone, for a gesture that has just changed what a drag will do.
/// Nothing on the Mac.
namespace haptics
{
   #if defined (TARGET_OS_IPHONE) && TARGET_OS_IPHONE
    void armed();
   #else
    inline void armed() {}
   #endif
}
