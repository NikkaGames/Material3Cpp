#pragma once

#include "assets.hpp"
#include "media_ops.hpp"
#include <m3/ui.hpp>
#include <memory>
#include <optional>
#include <string>

namespace demo {

class Gallery {
public:
    explicit Gallery(m3::Canvas& canvas);
    Gallery(m3::Canvas& canvas, AssetRead read, MediaOps media = {});
    ~Gallery();
    void resize(int width, int height, float density, m3::Insets insets = {}, float font_scale = 1);
    bool frame(double seconds);
    double nextWake() const;
    // 0 = down, 1 = move, 2 = up, 3 = cancel; coordinates are window pixels.
    void pointer(int phase, float x, float y, double seconds = -1);
    bool zoom(float factor, float x, float y, m3::Vec2 delta = {});
    void zoomEnd(bool canceled);
    bool start_xform(m3::Vec2 at);
    void xform(m3::TransformAt sample);
    void end_xform(bool canceled);
    bool back();
    std::optional<m3::EditState> textInput() const;
    std::optional<m3::TextCmd> take_text_cmd();
    bool setTextInput(m3::EditState value);
    bool textKey(m3::TextKey key, bool extend = false);
    bool commitText(const std::string& text);
    bool textAction();
    bool empty_deletes(int count);
    bool focusNext(bool reverse = false);
    void clearTextFocus();
    void pause();
    bool dark() const;
    bool lightIcons() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace demo
