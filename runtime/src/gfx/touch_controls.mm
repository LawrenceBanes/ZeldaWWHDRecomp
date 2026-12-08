#include "touch_controls.h"

#if defined(WWHD_TVOS) && !TARGET_OS_TV
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#include "../input.h"
#include "../platform/touch_controller_model.h"
#include "../windcrafter/adapter.hpp"

using namespace touch_controller;

@interface WWTouchSettingsController : UIViewController
- (instancetype)initWithControls:(WWTouchControlsView*)controls;
@end

@interface WWTouchControlsView ()
- (void)saveSettings;
- (void)restoreDefaults;
- (void)beginLayoutEditing;
- (void)finishLayoutEditing;
- (void)resetTouches;
- (void)updatePad;
- (void)windcrafterButtonPressed:(UIButton*)button;
- (void)layoutWindcrafterButtons;
- (void)refreshWindcrafterButtons;
@end

@interface WWTouchControlsView (TouchSettingsPrivate)
- (float)numericSetting:(NSInteger)index;
- (BOOL)booleanSetting:(NSInteger)index;
- (void)setNumericSetting:(NSInteger)index value:(float)value;
- (void)setBooleanSetting:(NSInteger)index value:(BOOL)value;
- (void)restoreDefaults;
- (void)beginLayoutEditing;
@end

@implementation WWTouchControlsView {
    Settings _settings;
    Tracker _tracker;
    Geometry _geometry;
    BOOL _tablet;
    BOOL _controllerConnected;
    BOOL _editing;
    CGSize _lastBounds;
    UIButton* _windcrafterButtons[5];
}

- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.backgroundColor = UIColor.clearColor;
        self.opaque = NO;
        self.multipleTouchEnabled = YES;
        self.exclusiveTouch = NO;
        self.contentMode = UIViewContentModeRedraw;
        _tablet = UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPad;
        _settings.layout = Layout::defaults(_tablet);
        NSUserDefaults* d = NSUserDefaults.standardUserDefaults;
        _settings.opacity = [d objectForKey:@"touchOpacity"] ? [d floatForKey:@"touchOpacity"] : .58f;
        _settings.size = [d objectForKey:@"touchSize"] ? [d floatForKey:@"touchSize"] : 1.f;
        _settings.sensitivity = [d objectForKey:@"touchSensitivity"] ? [d floatForKey:@"touchSensitivity"] : 1.f;
        _settings.deadzone = [d objectForKey:@"touchDeadzone"] ? [d floatForKey:@"touchDeadzone"] : .15f;
        _settings.shown = [d objectForKey:@"touchShown"] ? [d boolForKey:@"touchShown"] : YES;
        _settings.auto_hide = [d objectForKey:@"touchAutoHide"] ? [d boolForKey:@"touchAutoHide"] : YES;
        _settings.force_show = [d boolForKey:@"touchForceShow"];
        NSString* key = _tablet ? @"touchLayoutTablet" : @"touchLayoutPhone";
        NSString* encoded = [d stringForKey:key];
        if (encoded) Layout::decode(encoded.UTF8String ?: "", _settings.layout);
        _settings.sanitize();
        const char* titles[] = {"Minecraft", "Place", "Break", "‹ Slot", "Slot ›"};
        const char* labels[] = {"Toggle Minecraft building mode", "Place selected Minecraft block",
            "Break targeted Minecraft block", "Select previous Minecraft hotbar slot",
            "Select next Minecraft hotbar slot"};
        for (NSInteger i = 0; i < 5; ++i) {
            UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
            [button setTitle:[NSString stringWithUTF8String:titles[i]] forState:UIControlStateNormal];
            button.accessibilityLabel = [NSString stringWithUTF8String:labels[i]];
            button.titleLabel.font = [UIFont systemFontOfSize:13 weight:UIFontWeightSemibold];
            button.titleLabel.adjustsFontSizeToFitWidth = YES;
            button.titleLabel.minimumScaleFactor = .75;
            button.backgroundColor = [UIColor colorWithWhite:.05 alpha:.72];
            button.tintColor = UIColor.whiteColor;
            button.layer.cornerRadius = 9;
            button.layer.borderWidth = 1;
            button.layer.borderColor = [UIColor colorWithWhite:1 alpha:.6].CGColor;
            button.tag = i;
            [button addTarget:self action:@selector(windcrafterButtonPressed:) forControlEvents:UIControlEventTouchUpInside];
            [self addSubview:button];
            _windcrafterButtons[i] = button;
        }
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(applicationWillResign:)
            name:UIApplicationWillResignActiveNotification object:nil];
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(applicationWillResign:)
            name:UIApplicationDidEnterBackgroundNotification object:nil];
    }
    return self;
}

- (void)dealloc { [[NSNotificationCenter defaultCenter] removeObserver:self]; [self resetTouches]; }
- (void)applicationWillResign:(NSNotification*)n { (void)n; [self resetTouches]; }
- (BOOL)controlsVisible { return _settings.controls_visible(_controllerConnected); }
- (CGRect)gearRect {
    const CGPoint c = CGPointMake(_geometry.safe.x + .955f * _geometry.safe.width,
                                  _geometry.safe.y + .105f * _geometry.safe.height);
    const CGFloat r = MAX(22.f, _geometry.unit * .04f);
    return CGRectMake(c.x-r, c.y-r, 2*r, 2*r);
}
- (CGRect)doneRect {
    const CGFloat w = MAX(76.f, _geometry.unit * .20f), h = MAX(36.f, _geometry.unit * .09f);
    return CGRectMake(_geometry.safe.x + (_geometry.safe.width-w)*.5f,
                      _geometry.safe.y + .08f*_geometry.safe.height, w, h);
}
- (void)rebuildGeometry {
    UIEdgeInsets i = self.safeAreaInsets;
    _geometry = touch_controller::geometry({0,0,(float)self.bounds.size.width,(float)self.bounds.size.height},
        {(float)i.left,(float)i.top,(float)i.right,(float)i.bottom}, _settings.layout, _settings.size);
}
- (void)layoutSubviews {
    [super layoutSubviews];
    if (!CGSizeEqualToSize(_lastBounds, self.bounds.size)) {
        _lastBounds = self.bounds.size;
        [self resetTouches];
    }
    [self rebuildGeometry];
    [self layoutWindcrafterButtons];
    [self setNeedsDisplay];
}
- (void)safeAreaInsetsDidChange { [super safeAreaInsetsDidChange]; [self rebuildGeometry]; [self layoutWindcrafterButtons]; [self setNeedsDisplay]; }

- (BOOL)pointInside:(CGPoint)p withEvent:(UIEvent*)event {
    (void)event;
    if (_editing || CGRectContainsPoint([self gearRect], p)) return YES;
    if (![self controlsVisible]) return NO;
    for (NSInteger i = 0; i < 5; ++i) {
        UIButton* button = _windcrafterButtons[i];
        if (!button.hidden && CGRectContainsPoint(button.frame, p)) return YES;
    }
    return touch_controller::hit_control({(float)p.x,(float)p.y}, _geometry) >= 0;
}

- (void)layoutWindcrafterButtons {
    if (!_windcrafterButtons[0]) return;
    const BOOL shown = [self controlsVisible] && !_editing;
    const BOOL enabled = windcrafter::adapter::touch_mode_enabled();
    CGRect safe = UIEdgeInsetsInsetRect(self.bounds, self.safeAreaInsets);
    CGFloat height = MAX(34.f, MIN(42.f, _geometry.unit * .085f));
    CGFloat gap = 7.f;
    CGFloat width = MAX(62.f, MIN(82.f, (safe.size.width - 4.f * gap) / 5.f));
    CGFloat rowWidth = width * 5.f + gap * 4.f;
    CGFloat left = CGRectGetMidX(safe) - rowWidth * .5f;
    CGFloat top = CGRectGetMinY(safe) + 8.f;
    _windcrafterButtons[0].frame = CGRectMake(CGRectGetMidX(safe) - width * .65f, top, width * 1.3f, height);
    _windcrafterButtons[0].hidden = !shown;
    _windcrafterButtons[0].accessibilityValue = enabled ? @"On" : @"Off";
    _windcrafterButtons[0].accessibilityLabel = enabled ? @"Turn Minecraft building mode off" : @"Turn Minecraft building mode on";
    for (NSInteger i = 1; i < 5; ++i) {
        _windcrafterButtons[i].frame = CGRectMake(left + (i - 1) * (width + gap), top + height + gap, width, height);
        _windcrafterButtons[i].hidden = !shown || !enabled;
    }
}

- (void)refreshWindcrafterButtons {
    [self layoutWindcrafterButtons];
    [self setNeedsDisplay];
}

- (void)windcrafterButtonPressed:(UIButton*)button {
    switch (button.tag) {
        case 0: windcrafter::adapter::touch_set_mode(!windcrafter::adapter::touch_mode_enabled()); break;
        case 1: windcrafter::adapter::touch_place(); break;
        case 2: windcrafter::adapter::touch_break(); break;
        case 3: windcrafter::adapter::touch_hotbar(-1); break;
        case 4: windcrafter::adapter::touch_hotbar(1); break;
        default: break;
    }
    [self layoutWindcrafterButtons];
    [self setNeedsDisplay];
}

- (uint64_t)identity:(UITouch*)t { return (uint64_t)(uintptr_t)(__bridge void*)t; }
- (BOOL)isGear:(CGPoint)p { return CGRectContainsPoint([self gearRect], p); }
- (BOOL)isDone:(CGPoint)p { return CGRectContainsPoint([self doneRect], p); }
- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    (void)event;
    for (UITouch* t in touches) {
        const CGPoint cg=[t locationInView:self];
        const touch_controller::Point p={(float)cg.x,(float)cg.y};
        if ([self isGear:cg]) { [self showSettings]; continue; }
        if (_editing && [self isDone:cg]) { [self finishLayoutEditing]; continue; }
        if (!_editing && ![self controlsVisible]) continue;
        _tracker.begin([self identity:t], p, _geometry, _editing);
    }
    [self updatePad];
    [self setNeedsDisplay];
}
- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    (void)event;
    for (UITouch* t in touches) {
        CGPoint cg=[t locationInView:self];
        _tracker.move([self identity:t], {(float)cg.x,(float)cg.y}, _geometry, _settings.layout);
    }
    _settings.layout.sanitize();
    [self rebuildGeometry];
    [self updatePad];
    [self setNeedsDisplay];
}
- (void)endTouches:(NSSet<UITouch*>*)touches {
    for (UITouch* t in touches) {
        const uint64_t id=[self identity:t];
        const bool wasEditing=_tracker.editing_touch(id);
        _tracker.end(id);
        if (wasEditing) [self saveSettings];
    }
    [self updatePad];
    [self setNeedsDisplay];
}
- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { (void)event; [self endTouches:touches]; }
- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { (void)event; [self endTouches:touches]; }

- (void)updatePad {
    const State s = _tracker.state(_geometry, _settings.deadzone, _settings.sensitivity);
    input::PadState p{};
    p.buttons=s.buttons; p.lx=s.lx; p.ly=s.ly; p.rx=s.rx; p.ry=s.ry;
    input::set_touch_controller(p, _tracker.control_active(LeftStick), _tracker.control_active(RightStick));
}
- (void)resetTouches {
    _tracker.reset();
    [self updatePad];
    [self setNeedsDisplay];
}
- (void)setPhysicalControllerConnected:(BOOL)connected {
    if (_controllerConnected == connected) return;
    _controllerConnected=connected;
    if (connected && _settings.auto_hide && !_settings.force_show) [self resetTouches];
    [self setNeedsDisplay];
}

- (void)saveSettings {
    _settings.sanitize();
    NSUserDefaults* d=NSUserDefaults.standardUserDefaults;
    [d setFloat:_settings.opacity forKey:@"touchOpacity"];
    [d setFloat:_settings.size forKey:@"touchSize"];
    [d setFloat:_settings.sensitivity forKey:@"touchSensitivity"];
    [d setFloat:_settings.deadzone forKey:@"touchDeadzone"];
    [d setBool:_settings.shown forKey:@"touchShown"];
    [d setBool:_settings.auto_hide forKey:@"touchAutoHide"];
    [d setBool:_settings.force_show forKey:@"touchForceShow"];
    const std::string encodedLayout = _settings.layout.encode();
    [d setObject:[NSString stringWithUTF8String:encodedLayout.c_str()]
          forKey:(_tablet ? @"touchLayoutTablet" : @"touchLayoutPhone")];
    [d synchronize];
}
- (void)restoreDefaults {
    _settings=Settings{};
    _settings.layout=Layout::defaults(_tablet);
    [self resetTouches]; [self saveSettings];
}
- (void)beginLayoutEditing {
    [self.window.rootViewController dismissViewControllerAnimated:YES completion:nil];
    [self resetTouches]; _editing=YES; [self setNeedsDisplay];
}
- (void)finishLayoutEditing {
    _editing=NO; [self resetTouches]; [self saveSettings];
}
- (float)numericSetting:(NSInteger)index {
    switch (index) { case 0:return _settings.opacity;case 1:return _settings.size;case 2:return _settings.sensitivity;case 3:return _settings.deadzone;default:return 0; }
}
- (BOOL)booleanSetting:(NSInteger)index {
    switch (index) { case 4:return _settings.shown;case 5:return _settings.auto_hide;case 6:return _settings.force_show;default:return NO; }
}
- (void)setNumericSetting:(NSInteger)index value:(float)value {
    switch (index) { case 0:_settings.opacity=value;break;case 1:_settings.size=value;break;case 2:_settings.sensitivity=value;break;case 3:_settings.deadzone=value;break; }
    _settings.sanitize(); [self rebuildGeometry]; [self saveSettings]; [self setNeedsDisplay];
}
- (void)setBooleanSetting:(NSInteger)index value:(BOOL)value {
    switch (index) { case 4:_settings.shown=value;break;case 5:_settings.auto_hide=value;break;case 6:_settings.force_show=value;break; }
    _settings.sanitize(); [self saveSettings];
    if (![self controlsVisible]) [self resetTouches];
    [self setNeedsDisplay];
}
- (void)showSettings {
    if (!self.window.rootViewController) return;
    UIViewController* root=self.window.rootViewController;
    if (root.presentedViewController) return;
    [self resetTouches];
    WWTouchSettingsController* c=[[WWTouchSettingsController alloc] initWithControls:self];
    c.modalPresentationStyle=UIDevice.currentDevice.userInterfaceIdiom==UIUserInterfaceIdiomPad ? UIModalPresentationFormSheet : UIModalPresentationPageSheet;
    [root presentViewController:c animated:YES completion:nil];
}

- (void)drawCircle:(CGPoint)c radius:(CGFloat)r label:(NSString*)label pressed:(BOOL)pressed alpha:(CGFloat)alpha {
    CGContextRef ctx=UIGraphicsGetCurrentContext();
    CGRect rect=CGRectMake(c.x-r,c.y-r,2*r,2*r);
    UIColor* border=[UIColor colorWithWhite:1 alpha:alpha];
    UIColor* fill=[UIColor colorWithWhite:pressed?0.94:0.08 alpha:pressed?alpha*.42:alpha*.25];
    CGContextSetFillColorWithColor(ctx,fill.CGColor); CGContextFillEllipseInRect(ctx,rect);
    CGContextSetStrokeColorWithColor(ctx,border.CGColor); CGContextSetLineWidth(ctx,MAX(1, r*.055)); CGContextStrokeEllipseInRect(ctx,rect);
    NSDictionary* attrs=@{NSFontAttributeName:[UIFont systemFontOfSize:MAX(10,r*.66) weight:UIFontWeightSemibold], NSForegroundColorAttributeName:border};
    CGSize size=[label sizeWithAttributes:attrs]; [label drawInRect:CGRectMake(c.x-size.width/2,c.y-size.height/2,size.width,size.height) withAttributes:attrs];
}
- (void)drawRect:(CGRect)rect {
    (void)rect;
    [self rebuildGeometry];
    const bool shown=[self controlsVisible];
    const CGFloat alpha=_settings.opacity;
    if (shown || _editing) {
        State state=_tracker.state(_geometry,_settings.deadzone,_settings.sensitivity);
        for (unsigned i=0;i<Count;i++) {
            const CGPoint c=CGPointMake(_geometry.center[i].x,_geometry.center[i].y);
            const CGFloat r=_geometry.radius[i];
            if ((Control)i==LeftStick || (Control)i==RightStick) {
                CGContextRef ctx=UIGraphicsGetCurrentContext(); CGRect outer=CGRectMake(c.x-r,c.y-r,2*r,2*r);
                UIColor* line=[UIColor colorWithWhite:1 alpha:alpha*.75];
                CGContextSetStrokeColorWithColor(ctx,line.CGColor); CGContextSetLineWidth(ctx,MAX(1,r*.045));
                CGContextSetFillColorWithColor(ctx,[UIColor colorWithWhite:.06 alpha:alpha*.18].CGColor); CGContextFillEllipseInRect(ctx,outer); CGContextStrokeEllipseInRect(ctx,outer);
                CGFloat x=(Control)i==LeftStick?state.lx:state.rx, y=(Control)i==LeftStick?state.ly:state.ry;
                CGFloat knob=r*.45f; CGPoint k=CGPointMake(c.x+x*r*.68f,c.y-y*r*.68f);
                CGRect kr=CGRectMake(k.x-knob,k.y-knob,knob*2,knob*2);
                CGContextSetFillColorWithColor(ctx,[UIColor colorWithWhite:.94 alpha:alpha*.72].CGColor); CGContextFillEllipseInRect(ctx,kr);
                CGContextSetStrokeColorWithColor(ctx,line.CGColor); CGContextStrokeEllipseInRect(ctx,kr);
            } else {
                NSString* label=@"";
                switch ((Control)i) {
                    case A:label=@"A";break;case B:label=@"B";break;case X:label=@"X";break;case Y:label=@"Y";break;
                    case DUp:label=@"▲";break;case DDown:label=@"▼";break;case DLeft:label=@"◀";break;case DRight:label=@"▶";break;
                    case L:label=@"L";break;case R:label=@"R";break;case ZL:label=@"ZL";break;case ZR:label=@"ZR";break;
                    case Plus:label=@"+";break;case Minus:label=@"−";break;default:break;
                }
                const bool down=(state.buttons & button_bit((Control)i))!=0;
                [self drawCircle:c radius:r label:label pressed:down alpha:alpha];
            }
        }
    }
    const CGRect gear=[self gearRect];
    [self drawCircle:CGPointMake(CGRectGetMidX(gear),CGRectGetMidY(gear)) radius:CGRectGetWidth(gear)*.5 label:@"⚙" pressed:NO alpha:MAX(.58,alpha)];
    if (_editing) {
        CGRect d=[self doneRect]; UIBezierPath* p=[UIBezierPath bezierPathWithRoundedRect:d cornerRadius:CGRectGetHeight(d)*.5];
        [[UIColor colorWithWhite:.08 alpha:.82] setFill]; [p fill]; [[UIColor colorWithWhite:1 alpha:.8] setStroke]; p.lineWidth=1.5; [p stroke];
        NSDictionary* attrs=@{NSFontAttributeName:[UIFont systemFontOfSize:14 weight:UIFontWeightSemibold],NSForegroundColorAttributeName:UIColor.whiteColor};
        [@"Done" drawInRect:CGRectInset(d,0,8) withAttributes:attrs];
    }
}
@end

@implementation WWTouchSettingsController {
    __weak WWTouchControlsView* _controls;
    UIStackView* _stack;
}
- (instancetype)initWithControls:(WWTouchControlsView*)controls {
    if ((self=[super init])) { _controls=controls; self.title=@"Touch Controls"; }
    return self;
}
- (void)viewDidLoad {
    [super viewDidLoad]; self.view.backgroundColor=UIColor.systemBackgroundColor;
    UIScrollView* scroll=[UIScrollView new]; scroll.translatesAutoresizingMaskIntoConstraints=NO;
    [self.view addSubview:scroll];
    _stack=[[UIStackView alloc] init]; _stack.axis=UILayoutConstraintAxisVertical; _stack.spacing=16; _stack.translatesAutoresizingMaskIntoConstraints=NO;
    [scroll addSubview:_stack];
    UILayoutGuide* safe=self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [scroll.topAnchor constraintEqualToAnchor:safe.topAnchor constant:16],[scroll.bottomAnchor constraintEqualToAnchor:safe.bottomAnchor constant:-12],
        [scroll.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:20],[scroll.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-20],
        [_stack.topAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.topAnchor],[_stack.bottomAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.bottomAnchor],
        [_stack.leadingAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.leadingAnchor],[_stack.trailingAnchor constraintEqualToAnchor:scroll.contentLayoutGuide.trailingAnchor],
        [_stack.widthAnchor constraintEqualToAnchor:scroll.frameLayoutGuide.widthAnchor]]];
    UILabel* intro=[UILabel new]; intro.text=@"Adjust the on-screen controller. Drag controls in layout editing; changes are saved for this device size."; intro.numberOfLines=0; intro.font=[UIFont preferredFontForTextStyle:UIFontTextStyleFootnote]; [_stack addArrangedSubview:intro];
    [self addSlider:@"Control opacity" value:[_controls numericSetting:0] min:.15 max:.9 tag:0];
    [self addSlider:@"Control size" value:[_controls numericSetting:1] min:.7 max:1.5 tag:1];
    [self addSlider:@"Stick sensitivity" value:[_controls numericSetting:2] min:.5 max:2 tag:2];
    [self addSlider:@"Stick dead zone" value:[_controls numericSetting:3] min:0 max:.45 tag:3];
    [self addSwitch:@"Show touch controls" value:[_controls booleanSetting:4] tag:4];
    [self addSwitch:@"Hide when a controller connects" value:[_controls booleanSetting:5] tag:5];
    [self addSwitch:@"Show even while a controller is connected" value:[_controls booleanSetting:6] tag:6];
    [self addButton:@"Edit control layout" action:@selector(editLayout)];
    [self addButton:@"Restore Defaults" action:@selector(resetLayout)];
    [self addButton:@"Done" action:@selector(done)];
}
- (void)addSlider:(NSString*)title value:(float)value min:(float)min max:(float)max tag:(NSInteger)tag {
    UILabel* label=[UILabel new]; label.text=title; label.font=[UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline]; [_stack addArrangedSubview:label];
    UISlider* slider=[UISlider new]; slider.minimumValue=min; slider.maximumValue=max; slider.value=value; slider.tag=tag;
    slider.accessibilityLabel=title; [slider addTarget:self action:@selector(sliderChanged:) forControlEvents:UIControlEventValueChanged]; [_stack addArrangedSubview:slider];
}
- (void)addSwitch:(NSString*)title value:(BOOL)value tag:(NSInteger)tag {
    UIStackView* row=[UIStackView new]; row.axis=UILayoutConstraintAxisHorizontal; row.alignment=UIStackViewAlignmentCenter; row.spacing=12;
    UILabel* label=[UILabel new]; label.text=title; label.numberOfLines=0; label.font=[UIFont preferredFontForTextStyle:UIFontTextStyleSubheadline];
    UISwitch* toggle=[UISwitch new]; toggle.on=value; toggle.tag=tag; toggle.accessibilityLabel=title;
    [toggle addTarget:self action:@selector(switchChanged:) forControlEvents:UIControlEventValueChanged];
    [row addArrangedSubview:label]; [row addArrangedSubview:toggle]; [_stack addArrangedSubview:row];
}
- (void)addButton:(NSString*)title action:(SEL)action {
    UIButton* b=[UIButton buttonWithType:UIButtonTypeSystem]; [b setTitle:title forState:UIControlStateNormal]; b.titleLabel.font=[UIFont preferredFontForTextStyle:UIFontTextStyleHeadline];
    [b.heightAnchor constraintGreaterThanOrEqualToConstant:44].active=YES; [b addTarget:self action:action forControlEvents:UIControlEventTouchUpInside]; [_stack addArrangedSubview:b];
}
- (void)sliderChanged:(UISlider*)s {
    [_controls setNumericSetting:s.tag value:s.value];
}
- (void)switchChanged:(UISwitch*)s {
    [_controls setBooleanSetting:s.tag value:s.on];
}
- (void)editLayout { [_controls beginLayoutEditing]; }
- (void)resetLayout { [_controls restoreDefaults]; [self dismissViewControllerAnimated:NO completion:nil]; }
- (void)done { [self dismissViewControllerAnimated:YES completion:nil]; }
@end

namespace touch_controls {
static __weak WWTouchControlsView* g_view;
void set_view(WWTouchControlsView* view) { g_view=view; }
void controller_connection_changed(bool connected) {
    void (^apply)(void)=^{ [g_view setPhysicalControllerConnected:connected]; };
    if (NSThread.isMainThread) apply(); else dispatch_async(dispatch_get_main_queue(), apply);
}
void refresh_windcrafter_controls() {
    void (^apply)(void)=^{ [g_view refreshWindcrafterButtons]; };
    if (NSThread.isMainThread) apply(); else dispatch_async(dispatch_get_main_queue(), apply);
}
}
#endif
