#pragma once
#ifdef WWHD_TVOS
#import <TargetConditionals.h>
#if !TARGET_OS_TV
#import <UIKit/UIKit.h>

@interface WWTouchControlsView : UIView
- (void)setPhysicalControllerConnected:(BOOL)connected;
- (void)showSettings;
@end

namespace touch_controls {
void set_view(WWTouchControlsView* view);
void controller_connection_changed(bool connected);
void refresh_windcrafter_controls();
}
#endif
#endif
