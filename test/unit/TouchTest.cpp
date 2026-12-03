// Touch input (X4 Pro, Picco): taps and swipes as the screens see them.
// Driven through the real Application with touch strokes in panel pixels,
// the way the touch driver delivers them (platforms/esp32/touch.h).

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "AppHarness.h"

using namespace microreader;
using namespace app_harness;

namespace {

// Panel pixel for a portrait (Deg90) logical point: the inverse of
// DrawBuffer's mapping.
void panel_at(int lx, int ly, int& px, int& py) {
  px = ly + DisplayFrame::kPanelOffsetX;
  py = DisplayFrame::kPhysicalHeight - 1 - lx;
}

// A finished touch from logical (x0, y0) to (x1, y1).
ButtonState stroke(int x0, int y0, int x1, int y1) {
  ButtonState s;
  int px = 0, py = 0;
  panel_at(x0, y0, px, py);
  s.touched = true;
  s.touch_x0 = static_cast<int16_t>(px);
  s.touch_y0 = static_cast<int16_t>(py);
  panel_at(x1, y1, px, py);
  s.touch_x1 = static_cast<int16_t>(px);
  s.touch_y1 = static_cast<int16_t>(py);
  return s;
}

ButtonState touch_tap(int x, int y) {
  return stroke(x, y, x, y);
}

class TouchTest : public AppFixture {
 protected:
  void SetUp() override {
    AppFixture::SetUp();
    use_books({"basic.epub", "multi_chapter.epub"});
  }

  // A logical y where the list on top shows item `index`, or -1.
  int row_y(const ListMenuScreen& list, int index) const {
    for (int y = 0; y < buf_.height(); ++y)
      if (list.row_at(y) == index)
        return y;
    return -1;
  }
};

TEST_F(TouchTest, GestureDecoding) {
  int x = 0, y = 0;
  EXPECT_EQ(buf_.touch_gesture(ButtonState{}, x, y), DrawBuffer::TouchGesture::None);
  EXPECT_EQ(buf_.touch_gesture(touch_tap(100, 200), x, y), DrawBuffer::TouchGesture::Tap);
  EXPECT_EQ(x, 100);
  EXPECT_EQ(y, 200);
  EXPECT_EQ(buf_.touch_gesture(stroke(100, 200, 110, 215), x, y), DrawBuffer::TouchGesture::Tap);
  EXPECT_EQ(buf_.touch_gesture(stroke(300, 400, 100, 410), x, y), DrawBuffer::TouchGesture::SwipeLeft);
  EXPECT_EQ(buf_.touch_gesture(stroke(100, 400, 300, 390), x, y), DrawBuffer::TouchGesture::SwipeRight);
  EXPECT_EQ(buf_.touch_gesture(stroke(240, 600, 250, 200), x, y), DrawBuffer::TouchGesture::SwipeUp);
  EXPECT_EQ(buf_.touch_gesture(stroke(240, 200, 230, 600), x, y), DrawBuffer::TouchGesture::SwipeDown);
}

// The hint band matches where draw_nav_hints_ draws ◀ ▶ ▼ ▲.
TEST_F(TouchTest, HintBandMatchesTheHints) {
  const int bottom = buf_.height() - 20;  // inside the band
  const int pair0 = 480 * 163 / 550, pair1 = 480 - pair0;
  const int centres[4] = {pair0 - 50, pair0 + 50, pair1 - 50, pair1 + 50};
  for (int i = 0; i < 4; ++i) {
    int px = 0, py = 0;
    panel_at(centres[i], bottom, px, py);
    EXPECT_EQ(DrawBuffer::hint_button_at(px, py), i) << "hint " << i;
  }
  int px = 0, py = 0;
  panel_at(240, buf_.height() / 2, px, py);
  EXPECT_EQ(DrawBuffer::hint_button_at(px, py), -1);  // the middle of the screen
}

TEST_F(TouchTest, TapARowOpensIt) {
  start_app();
  ASSERT_EQ(top(), "Books");
  MainMenu& menu = *app_->main_menu();
  // Find a book row (row 0 is Finished Books) and tap it.
  int book_row = -1;
  for (int i = 1; i < menu.count() && book_row < 0; ++i)
    if (row_y(menu, i) >= 0)
      book_row = i;
  ASSERT_GE(book_row, 0);
  tick(touch_tap(240, row_y(menu, book_row) + 2));
  EXPECT_EQ(top(), "Reader");
}

TEST_F(TouchTest, TapOutsideTheRowsDoesNothing) {
  start_app();
  ASSERT_EQ(top(), "Books");
  const int before = app_->main_menu()->selected_index();
  tick(touch_tap(240, 2));  // the title area
  EXPECT_EQ(top(), "Books");
  EXPECT_EQ(app_->main_menu()->selected_index(), before);
}

TEST_F(TouchTest, SwipeRightGoesBack) {
  start_app();
  ASSERT_EQ(top(), "Books");
  tap(Button::Button0);  // Books → Settings? (◀ on the book list)
  const std::string after_back = top();
  // Start again from the list and swipe instead of pressing ◀.
  app_.reset();
  start_app();
  ASSERT_EQ(top(), "Books");
  tick(stroke(100, 400, 350, 405));
  EXPECT_EQ(top(), after_back);
}

TEST_F(TouchTest, ReaderTapZones) {
  start_app();
  // Open the multi-chapter book (several pages) with the buttons.
  const std::string path = book_path("multi_chapter.epub");
  for (int guard = 0; guard < 12 && app_->main_menu()->current_book_path() != path; ++guard)
    tap(Button::Button2);
  ASSERT_EQ(app_->main_menu()->current_book_path(), path);
  tap(Button::Button1);
  ASSERT_EQ(top(), "Reader");
  tick();

  const int mid_y = buf_.height() / 2;
  const std::vector<uint8_t> first = display_.last;

  // Right third: next page.
  tick(touch_tap(440, mid_y));
  ASSERT_EQ(top(), "Reader");
  const std::vector<uint8_t> second = display_.last;
  EXPECT_NE(first, second);

  // Left third: back to the first page.
  tick(touch_tap(40, mid_y));
  EXPECT_EQ(display_.last, first);

  // Swipe left: next page again.
  tick(stroke(400, mid_y, 100, mid_y + 5));
  EXPECT_EQ(display_.last, second);

  // Swipe right: previous page.
  tick(stroke(100, mid_y, 400, mid_y));
  EXPECT_EQ(display_.last, first);

  // Middle: the book menu.
  tick(touch_tap(240, mid_y));
  EXPECT_EQ(top(), "Options");
}

TEST_F(TouchTest, HomePageTaps) {
  covers_home_ = true;
  start_app();
  ASSERT_EQ(top(), "Home");
  HomeScreen& home = *app_->home_screen();
  const int library = home.book_count() + 1;
  int ly = -1;
  for (int y = 0; y < buf_.height() && ly < 0; ++y)
    if (home.item_at(buf_, 240, y) == library)
      ly = y;
  ASSERT_GE(ly, 0);
  tick(touch_tap(240, ly));
  EXPECT_EQ(top(), "Books");
}

TEST_F(TouchTest, ButtonsStillWork) {
  // Without a touch, nothing about the buttons changes.
  start_app();
  ASSERT_EQ(top(), "Books");
  tick(ButtonState{});
  EXPECT_EQ(top(), "Books");
  tap(Button::Button1);
  EXPECT_NE(top(), "Books");
}

}  // namespace
