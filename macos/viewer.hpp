#pragma once
#import <AppKit/AppKit.h>
@interface ARViewer : NSView
- (void)openURL:(NSURL*)url;
- (void)choose:(id)sender;
- (void)findPhotos:(id)sender;
- (BOOL)mayLeave;
- (void)shutdown;
- (BOOL)performCheck:(NSURL*)samples output:(NSURL*)output;
@end
