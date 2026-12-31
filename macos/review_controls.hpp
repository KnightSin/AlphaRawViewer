#pragma once
#include "chrome.hpp"

namespace ui {
enum ReviewTool {
    Keep,Unflag,Reject,Stars0,Stars5=Stars0+5,Color0,Color5=Color0+5,OnlyThis,Selected,
    ResetFilters,FlagKeep,FlagNone,FlagReject,AtLeast1,AtLeast5=AtLeast1+4,
    MatchRed,MatchPurple=MatchRed+4,WithJpeg,ReverseOrder,PauseFilters,
    Protect,FilterBar,QuickMark,UndoMark,RedoMark,ControlCount
};
inline constexpr unsigned swatches[]{0x8592a8,0xf07375,0xf7c653,0x5ccc86,0x689ffe,0xb98afb};
inline constexpr int flags[]{1,0,-1};
inline constexpr unsigned flagInk[]{0x65d49a,0x96c0ff,0xf37c81};
void stars(NSRect r,int count,double size);
}
@interface ARReviewButton : NSButton
@property BOOL active;
@end
@interface ARReviewControls : NSObject {
@public
    NSSearchField* search;
    ARReviewButton* buttons[ui::ControlCount];
    NSRect countRect,starLabel;
    CGFloat folderEnd;
}
- (instancetype)initWithHost:(NSView<NSSearchFieldDelegate>*)view action:(SEL)action;
- (void)arrange:(const ui::Layout&)l browser:(const alpha::Browser&)browser right:(CGFloat)right;
- (void)sync:(const alpha::Browser&)browser busy:(BOOL)scanning;
- (void)drawStrip:(const ui::Layout&)l browser:(const alpha::Browser&)browser;
@end
