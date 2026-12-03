#include "door_prompt.hpp"

#import <AppKit/AppKit.h>

namespace anima
{
void SetWalkthroughTitle(ludus::platform::NativeWindowInfo native, const char* title) noexcept
{
    NSWindow* windowOrNull = (__bridge NSWindow*)native.CocoaWindow;
    if (windowOrNull != nil)
    {
        @autoreleasepool
        {
            windowOrNull.title = [NSString stringWithUTF8String:title];
        }
    }
}
} // namespace anima
