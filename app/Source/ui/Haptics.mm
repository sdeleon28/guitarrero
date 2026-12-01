#include "Haptics.h"

#import <UIKit/UIKit.h>

namespace haptics
{
    void armed()
    {
        auto* generator = [[UIImpactFeedbackGenerator alloc] initWithStyle: UIImpactFeedbackStyleMedium];
        [generator impactOccurred];
       #if ! __has_feature (objc_arc)
        [generator release];
       #endif
    }
}
