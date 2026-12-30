// The phone's side of the touch controls: the size of the display that is in
// use, the parts of it that are covered (camera, rounded corners), small bumps.
#include "pad.h"

#import <UIKit/UIKit.h>

// The window comes and goes between the list and a game; the numbers stay.
static UIEdgeInsets lastInsets = { 0, 0, 0, 0 };
static CGSize lastSize = { 0, 0 };

static void look()
{
    for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
        if (![scene isKindOfClass:[UIWindowScene class]]) continue;
        UIWindow* window = ((UIWindowScene*)scene).windows.firstObject;
        if (window == nil || window.bounds.size.width <= 0) continue;
        lastInsets = window.safeAreaInsets;
        lastSize = window.bounds.size;
        return;
    }
}

void padPhoneInsets(int* left, int* top, int* right, int* bottom)
{
    look();
    *left = static_cast<int>(lastInsets.left + 0.5);
    *top = static_cast<int>(lastInsets.top + 0.5);
    *right = static_cast<int>(lastInsets.right + 0.5);
    // The line at the bottom fades away while playing, so the picture may
    // reach down there.
    *bottom = lastInsets.bottom <= 34 ? 0 : static_cast<int>(lastInsets.bottom + 0.5);
}

bool padPhoneSize(int* width, int* height)
{
    look();
    *width = static_cast<int>(lastSize.width + 0.5);
    *height = static_cast<int>(lastSize.height + 0.5);
    return lastSize.width > 0;
}

void padPhoneStay(bool on)
{
    static UIBackgroundTaskIdentifier task = UIBackgroundTaskInvalid;
    UIApplication* app = UIApplication.sharedApplication;
    if (task != UIBackgroundTaskInvalid) {
        [app endBackgroundTask:task];
        task = UIBackgroundTaskInvalid;
    }
    if (on) {
        task = [app beginBackgroundTaskWithExpirationHandler:^{
            [app endBackgroundTask:task];
            task = UIBackgroundTaskInvalid;
        }];
    }
}

void padPhoneBump(int strength)
{
    static UIImpactFeedbackGenerator* light = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
    static UIImpactFeedbackGenerator* firm = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleMedium];
    [(strength > 0 ? firm : light) impactOccurred];
}
