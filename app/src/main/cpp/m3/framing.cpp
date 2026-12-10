#include <m3/framing.hpp>

#include <m3/ink.hpp>

namespace m3 {
namespace {

Rect square(Rect box) {
    const float side = std::min(box.w, box.h);
    return {box.x + (box.w - side) / 2, box.y + (box.h - side) / 2, side, side};
}

Rect place(const ImageBitmap& photo, const CropPose& pose, Rect board) {
    const auto fit = ink_fit(board, photo);
    const float w = fit.w * pose.zoom, h = fit.h * pose.zoom;
    return {board.x + (.5f + pose.x) * board.w - w / 2,
            board.y + (.5f + pose.y) * board.h - h / 2, w, h};
}

ImageBitmap art_tile(const ImageBitmap& photo, const CropPose& pose, int side, const std::function<bool()>& stop) {
    const auto art = place(photo, pose, {0, 0, 1, 1});
    StoryLayers layers;
    layers.layers.push_back({photo, {art.x + art.w / 2, art.y + art.h / 2}, {art.w, art.h}});
    return flatten_layers(ImageBitmap(side, side, std::vector<std::uint8_t>(std::size_t(side) * side * 4)), layers, stop);
}

CropPose bound(CropPose pose, const ImageBitmap& photo) {
    const auto fit = ink_fit({0, 0, 1, 1}, photo);
    // Keep the center of at least one of the two rectangles over the other on each axis.
    const float dx = std::max(1.f, fit.w * pose.zoom) * .5f;
    const float dy = std::max(1.f, fit.h * pose.zoom) * .5f;
    pose.x = std::clamp(pose.x, -dx, dx);
    pose.y = std::clamp(pose.y, -dy, dy);
    return pose;
}

ImageBitmap checks(float side) {
    constexpr int tile = 10;
    const int pixels = std::clamp(int(std::ceil(side)), 1, 512);
    const float step = side / (pixels * tile);
    std::vector<std::uint8_t> rgba(std::size_t(pixels) * pixels * 4, 255);
    for (int y = 0; y < pixels; ++y) {
        const int row = int((y + .5f) * step);
        for (int x = 0; x < pixels; ++x) {
            const bool light = ((int((x + .5f) * step) + row) % 2) == 0;
            rgba[(std::size_t(y) * pixels + x) * 4 + 3] = light ? 40 : 0;
        }
    }
    return ImageBitmap(pixels, pixels, std::move(rgba));
}

Gestures crop_touch(const ImageBitmap& photo, State<CropPose> pose, State<bool> pair,
                    std::function<void(TouchAt)> tap) {
    Gestures touch;
    touch.track = [pose, pair, photo, tap = std::move(tap), start = CropPose{}, hit = Vec2{},
                   moved = false](Pointer event, TouchAt at) mutable {
        if (event == Pointer::Down) {
            start = pose.get();
            hit = at.at;
            moved = false;
            return;
        }
        // A second finger takes over before the engine cancels single-finger tracking.
        if (pair.get()) return;
        if (event == Pointer::Cancel) {
            pose.set(start);
            return;
        }
        const float dx = at.at.x - hit.x, dy = at.at.y - hit.y;
        if (!moved && std::hypot(dx, dy) < 4) {
            // A tracked pan owns the sequence through release, including a stationary tap.
            if (event == Pointer::Up && tap && at.box.contains(at.at)) tap(at);
            return;
        }
        const float side = square(at.box).w;
        if (side <= 0) return;
        moved = true;
        pose.set(bound({start.x + dx / side, start.y + dy / side, start.zoom}, photo));
    };
    touch.transform = [pose, pair, photo, start = CropPose{}](Pointer event, TransformAt at) mutable {
        if (event == Pointer::Down) {
            start = pose.get();
            pair.set(true);
            return;
        }
        if (event != Pointer::Move) {
            if (event == Pointer::Cancel) pose.set(start);
            pair.set(false);
            return;
        }
        const auto board = square(at.box);
        if (board.w <= 0) return;
        const auto old = pose.get();
        const float zoom = std::clamp(old.zoom * at.scale, .5f, 6.f), ratio = zoom / old.zoom;
        const float dx = at.shift.x / board.w, dy = at.shift.y / board.h;
        // at.at is the new centroid. Scale about the previous one, then translate.
        const float px = (at.at.x - board.x) / board.w - .5f - dx;
        const float py = (at.at.y - board.y) / board.h - .5f - dy;
        pose.set(bound({px + (old.x - px) * ratio + dx, py + (old.y - py) * ratio + dy, zoom}, photo));
    };
    return touch;
}

} // namespace

m3::Rect maker_box(const m3::ImageBitmap& photo, const CropPose& pose, m3::Rect box) {
    return place(photo, pose, square(box));
}

void MakerCanvas(m3::ImageBitmap photo, m3::State<CropPose> pose, float side, bool enabled, float checker) {
    MakerCanvas(std::move(photo), pose, side, enabled, checker, {});
}

void MakerCanvas(m3::ImageBitmap photo, m3::State<CropPose> pose, float side, bool enabled, float checker,
                 m3::Gestures tools) {
        // Retain the board texture while the editor scales and fades into its confirmation preview.
    struct Board { int side = 0; ImageBitmap grid; };
    const auto saved = rememberLazy<std::shared_ptr<Board>>("make_checks", [] { return std::make_shared<Board>(); }).get();
    const int edge = std::max(1, int(std::ceil(side)));
    if (checker > 0 && (saved->grid.empty() || (checker >= .999f && saved->side != edge))) {
        saved->grid = checks(side);
        saved->side = edge;
    }
    const auto grid = saved->grid;
    const auto pair = remember<bool>("make_pinch", false, photo.identity());
    const auto view = pose.get();
    const auto tile = remember<std::shared_ptr<ImageBitmap>>("make_tile", [] { return std::make_shared<ImageBitmap>(); },
        photo.identity(), photo.revision(), view).get();
    const float px = density();
    auto mod = Modifier{}.size(side, side).key("make_canvas").input(enabled);
    if (enabled && !photo.empty()) {
        auto touch = crop_touch(photo, pose, pair, std::move(tools.tap));
        if (tools.track) touch.track = std::move(tools.track);
        mod = mod.gestures(std::move(touch));
    }
    CanvasDraw(mod, [=](Canvas& canvas, Rect box, float alpha) {
        const auto board = square(box);
        if (board.w <= 0 || alpha <= 0) return;
        const float r = board.w / 7;
        const std::array<float, 4> corners{r, r, r, r};
        if (checker > 0) canvas.image(board, grid, ContentScale::FillBounds, corners, {1, 1, 1, alpha * checker});
        if (photo.empty()) return;
        const auto art = place(photo, view, board);
        const bool corner_x = art.x < board.x + r || art.x + art.w > board.x + board.w - r;
        const bool corner_y = art.y < board.y + r || art.y + art.h > board.y + board.h - r;
        if (!corner_x || !corner_y) {
            canvas.clip(board);
            canvas.imageTurn(art, photo, 0, alpha);
            canvas.unclip();
            return;
        }
        if (view == CropPose{} && photo.width() == photo.height()) {
            canvas.image(board, photo, ContentScale::FillBounds, corners, {1, 1, 1, alpha});
            return;
        }
        // Mask in board coordinates so panning the photo cannot move the aperture's corners.
        if (tile->empty() || (tile->gpu_tex() && !tile->gpu_tex()->name())) {
            const int edge = 512;
            const float extent = edge / px;
            *tile = canvas.sprite({extent, extent}, [&](Canvas& layer) {
                layer.imageTurn(place(photo, view, {0, 0, extent, extent}), photo, 0, 1);
            });
            if (tile->empty() && !photo.gpu_tex()) *tile = art_tile(photo, view, edge, {});
        }
        if (!tile->empty()) canvas.image(board, *tile, ContentScale::FillBounds, corners, {1, 1, 1, alpha});
    });
}

m3::ImageBitmap crop_pack(const m3::ImageBitmap& photo, const CropPose& pose, bool emoji, const std::function<bool()>& stop, bool keep_board) {
    if (stop && stop()) throw std::runtime_error("media_cancelled");
    if (photo.empty() || photo.gpu_tex() || !std::isfinite(pose.x) || !std::isfinite(pose.y) ||
        !std::isfinite(pose.zoom) || pose.zoom <= 0) throw std::runtime_error("invalid_image");
    // Preserve the original image when the caller accepts unframed input.
    if (pose == CropPose{} && (!keep_board || (photo.width() == (emoji ? 100 : 512) && photo.height() == (emoji ? 100 : 512))))
        return photo;
    return art_tile(photo, pose, (emoji ? 100 : 512), stop);
}

} // namespace m3
