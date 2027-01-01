#pragma once
#import <AppKit/AppKit.h>
#define ALPHA_OPENING_URL 1
@interface ARViewer : NSView
- (instancetype)initWithFrame:(NSRect)frame openingURL:(NSURL*)request;
- (void)openURL:(NSURL*)url;
- (void)choose:(id)sender;
- (void)findPhotos:(id)sender;
- (void)undoMark:(id)sender;
- (void)redoMark:(id)sender;
- (BOOL)mayLeave;
- (void)shutdown;
- (BOOL)performCheck:(NSURL*)samples output:(NSURL*)output;
@end
