#pragma once
#include "chrome.hpp"

namespace ui {
enum ReviewTool {
    Keep,Unflag,Reject,Stars0,Stars5=Stars0+5,Color0,Color5=Color0+5,OnlyThis,Selected,
    ResetFilters,FlagKeep,FlagNone,FlagReject,AtLeast1,AtLeast5=AtLeast1+4,
    MatchRed,MatchPurple=MatchRed+4,WithJpeg,ReverseOrder,PauseFilters,
    Protect,FilterBar,QuickMark,UndoMark,RedoMark,ControlCount
};
inline constexpr int flags[]{1,0,-1};
int reviewIndex(desktop::Action);
}

@interface ARReviewControls : NSObject {
@public
    NSTextField* search;
    ARButton* buttons[ui::ControlCount];
}
- (instancetype)initWithHost:(NSView<NSTextFieldDelegate>*)view action:(SEL)action;
- (void)sync:(const alpha::Browser&)browser busy:(BOOL)scanning;
@end
