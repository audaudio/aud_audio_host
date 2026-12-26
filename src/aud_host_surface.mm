// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The surface of a unit: a window of its own on a Mac, a sheet over the app
// on iPhone and iPad.

#include <TargetConditionals.h>

#import <CoreAudioKit/CoreAudioKit.h>

#include "aud_host_plugin.hpp"

#if TARGET_OS_OSX
#import <AppKit/AppKit.h>
@interface AudHostSurface () <NSWindowDelegate>
@end
#else
#import <UIKit/UIKit.h>
#endif

@implementation AudHostSurface {
  AUAudioUnit* _unit;
  void (^_changed)(BOOL);
  NSString* _title;
  BOOL _gone;
#if TARGET_OS_OSX
  NSWindow* _window;
#else
  UINavigationController* _sheet;
#endif
}

+ (instancetype)show:(AUAudioUnit*)unit
               title:(NSString*)title
                done:(void (^)(BOOL, NSString*))done
             changed:(void (^)(BOOL))changed {
  AudHostSurface* surface = [[AudHostSurface alloc] init];
  surface->_unit = unit;
  surface->_title = [title copy];
  surface->_changed = [changed copy];
  [unit requestViewControllerWithCompletionHandler:^(
            AUViewControllerBase* controller) {
    dispatch_async(dispatch_get_main_queue(), ^{
      // Closed while the plugin was still thinking.
      if (surface->_gone) return done(NO, @"The surface was closed.");
      if (controller == nil) {
        surface->_gone = YES;
        return done(NO, @"The plugin has no surface.");
      }
      NSString* error = [surface present:controller];
      if (error != nil) {
        surface->_gone = YES;
        return done(NO, error);
      }
      done(YES, nil);
      changed(YES);
    });
  }];
  return surface;
}

// Tells once that the surface is gone.
- (void)went {
  if (_gone) return;
  _gone = YES;
  _changed(NO);
}

#if TARGET_OS_OSX

- (NSString*)present:(NSViewController*)controller {
  NSSize size = controller.preferredContentSize;
  if (size.width < 1 || size.height < 1) size = controller.view.frame.size;
  if (size.width < 1 || size.height < 1) size = NSMakeSize(640, 400);
  _window = [NSWindow windowWithContentViewController:controller];
  _window.releasedWhenClosed = NO;
  _window.styleMask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                      NSWindowStyleMaskMiniaturizable |
                      NSWindowStyleMaskResizable;
  _window.delegate = self;
  [_window setContentSize:size];
  [_window center];
  [self raise:_title];
  return nil;
}

- (void)raise:(NSString*)title {
  _title = [title copy];
  _window.title = _title;
  [_window makeKeyAndOrderFront:nil];
}

- (void)close {
  if (_window == nil) {
    [self went];
  } else {
    [_window close];
  }
}

- (void)windowWillClose:(NSNotification*)notification {
  // The view goes before the plugin does.
  _window.contentViewController = nil;
  _window.delegate = nil;
  [self went];
}

#else

- (NSString*)present:(UIViewController*)controller {
  UIViewController* top = nil;
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    if (![scene isKindOfClass:UIWindowScene.class]) continue;
    for (UIWindow* window in ((UIWindowScene*)scene).windows) {
      if (window.isKeyWindow) top = window.rootViewController;
    }
  }
  while (top.presentedViewController != nil) top = top.presentedViewController;
  if (top == nil) return @"There is no window to show the surface in.";
  controller.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc]
      initWithBarButtonSystemItem:UIBarButtonSystemItemDone
                           target:self
                           action:@selector(close)];
  controller.edgesForExtendedLayout = UIRectEdgeNone;
  _sheet = [[UINavigationController alloc] initWithRootViewController:controller];
  _sheet.modalPresentationStyle = UIModalPresentationPageSheet;
  // The knobs of a plugin are turned with the gesture that would pull the
  // sheet down.
  _sheet.modalInPresentation = YES;
  [self raise:_title];
  [top presentViewController:_sheet animated:YES completion:nil];
  return nil;
}

// A sheet lies in front already.
- (void)raise:(NSString*)title {
  _title = [title copy];
  _sheet.viewControllers.firstObject.title = _title;
}

- (void)close {
  if (_gone) return;
  [_sheet dismissViewControllerAnimated:YES completion:nil];
  [self went];
}

#endif

@end
