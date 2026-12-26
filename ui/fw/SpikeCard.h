// Story 41 (Epic 3 P1): the throwaway test card driven through ui/fw/Root.
// Exercises D41-b: full-canvas fill, rectangles, clipped text in the three
// system faces, the counted tap cell (sixteen simultaneous streams), the drag
// that leaves its box, the pinch target, one text field and the vertical
// scrollbar with the wheel. Retired in stories 48 and 49.

#pragma once

#include "ui/fw/SpikeRoot.h"

#include <cstdarg>
#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace gc
{
struct SpikeLayout
{
    struct Area
    {
        float x = 0.0f;
        float y = 0.0f;
        float w = 0.0f;
        float h = 0.0f;
    };

    Area tap;
    Area drag;
    Area pinch;
    Area field;
    Area scrollPanel;
    Area scrollTrack;

    static bool contains (const Area& area, float x, float y);
};

class SpikeCard final : public SpikeRoot::Content
{
public:
    explicit SpikeCard (std::function<void (const char*)> logSink = {});
    ~SpikeCard() override = default;

    void attachRoot (SpikeRoot& rootIn);

    static SpikeLayout computeLayout (int logicalW, int logicalH);

    void resized (int logicalW, int logicalH, float scale) override;
    void paint (SpikeCanvas& canvas) override;
    void pointerDown (int pointer, float x, float y, std::int64_t wallMs) override;
    void pointerMove (int pointer, float x, float y, std::int64_t wallMs) override;
    void pointerUp (int pointer, float x, float y, std::int64_t wallMs) override;
    void magnify (float x, float y, float factor, std::int64_t wallMs) override;
    void wheel (float x, float y, float dx, float dy) override;
    void textInput (const char* utf8) override;
    void key (Key key) override;

    // Selftest queries (Windows W152 evidence).
    int tapCount() const { return taps; }
    int streamCount() const { return streams; }
    int maxSimultaneous() const { return maxActive; }
    int outOfOrderCount() const { return outOfOrder; }
    bool dragContinuedOutside() const { return dragContinued; }
    bool releasedOutside() const { return dragReleasedOutside; }
    bool isFieldFocused() const { return fieldFocused; }
    const std::string& fieldContents() const { return fieldText; }
    float scrollPosition() const { return scrollOffset; }
    float zoomFactor() const { return zoom; }
    int activePointerCount() const { return static_cast<int> (active.size()); }

private:
    struct ActivePointer
    {
        float x = 0.0f;
        float y = 0.0f;
        bool isDrag = false;
        bool isScroll = false;
        float scrollStartY = 0.0f;
        float scrollStartOffset = 0.0f;
    };

    void logf (const char* fmt, ...) const;
    void logPointer (const char* op, int pointer, float x, float y, std::int64_t wallMs) const;
    void setFieldFocused (bool focused);
    void insertText (const char* utf8);
    void eraseBeforeCaret();
    void eraseAfterCaret();
    void moveCaret (int direction);
    float thumbTop() const;
    float maxScroll() const;

    SpikeRoot* root = nullptr;
    std::function<void (const char*)> logSink;

    int logicalW = 400;
    int logicalH = 800;
    float scale = 1.0f;
    SpikeLayout layout;

    std::map<int, ActivePointer> active;
    int taps = 0;
    int streams = 0;
    int maxActive = 0;
    int outOfOrder = 0;

    int dragPointer = -1;
    bool dragLeftBox = false;
    bool dragContinued = false;
    bool dragReleasedOutside = false;

    float zoom = 1.0f;

    std::string fieldText;
    bool fieldFocused = false;
    std::size_t caret = 0;

    float scrollOffset = 0.0f;
    int scrollPointer = -1;
};
}
