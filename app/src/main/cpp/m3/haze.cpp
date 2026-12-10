#include <m3/haze.hpp>

#include <m3/panel_tint.hpp>

#include <algorithm>
#include <cmath>

namespace m3 {
void HomeHaze(float height) {
        const auto surface = colorScheme().surface;
    const bool dark = surface.r + surface.g + surface.b < 1.5f;
    const auto tile = LocalHazeArt.current().noise;
    const BlurSpec spec{24, .25f, surface.opacity(dark ? .55f : .35f), .025f, -1, 16};
    // Keep the feather inside the fixed header and search area while rows scroll.
    CanvasDraw(Modifier{}.fillMaxWidth().height(height).input(false).key("inbox_fx"),
        [=](Canvas& canvas, Rect bounds, float alpha) {
            Rect sample = bounds;
            sample.h += spec.radius * 3;
            if (canvas.backdrop(bounds, sample, spec, tile, alpha)) return;

            const auto fill = surface.opacity(alpha);
            const float solid = bounds.h - spec.feather;
            const float edge = bounds.y + solid;
            canvas.rect({bounds.x, bounds.y, bounds.w, solid}, 0, fill);
            canvas.linearGradient({bounds.x, edge, bounds.w, spec.feather},
                {bounds.x, edge}, {bounds.x, bounds.y + bounds.h}, {{0, fill}, {1, fill.opacity(0)}});
        }, {}, DrawTime::Content);
}

void HazeBar(const m3::Modifier& mod, m3::Color base, float ramp, const m3::Content& content) {
    HazeBar(mod, base, {ramp, {}}, content);
}

void HazeBar(const m3::Modifier& mod, m3::Color base, m3::DrawFloat ramp, const m3::Content& content) {
        const auto tile = LocalHazeArt.current().noise;
    const bool dark = base.r + base.g + base.b < 1.5f;
    BlurSpec spec{24, .25f, base.opacity(dark ? .55f : .35f), .15f, ramp.target, 0,
                  std::max(0.f, mod.corner), mod.radii};
    CanvasDraw(mod, [spec, tile, base, live = ramp.live](Canvas& canvas, Rect bounds, float alpha) mutable {
        if (live) spec.ramp = *live;
        const Rect sample{bounds.x, bounds.y - (spec.ramp >= 0 ? spec.radius : 0.f),
                          bounds.w, bounds.h + spec.radius};
        if (canvas.backdrop(bounds, sample, spec, tile, alpha)) return;
        auto corners = spec.corners;
        if (std::all_of(corners.begin(), corners.end(), [](float radius) { return radius < 0; })) {
            canvas.rect(bounds, spec.corner, base.opacity(alpha));
        } else {
            std::replace(corners.begin(), corners.end(), -1.f, spec.corner);
            canvas.roundRect(bounds, corners, base.opacity(alpha));
        }
    }, content, ramp.live ? DrawTime::Frame : DrawTime::Content);
}

void HazePanel(const m3::Modifier& mod, m3::Color base, const m3::Content& content) {
        const bool dim = base.r + base.g + base.b < 1.5f;
    auto blur = panel_blur(base, dim, 24, std::max(0.f, mod.corner));
    blur.corners = mod.radii;
    CanvasDraw(mod, [blur, base](Canvas& canvas, Rect box, float alpha) {
        constexpr float pad = 38;
        const Rect sample{box.x - pad, box.y - pad, box.w + 2 * pad, box.h + 2 * pad};
        if (canvas.backdrop(box, sample, blur, {}, alpha)) return;
        auto corners = blur.corners;
        std::replace(corners.begin(), corners.end(), -1.f, blur.corner);
        canvas.roundRect(box, corners, base.opacity(alpha));
    }, content, DrawTime::Content);
}

void FindFace(const m3::Modifier& mod, float glass, const m3::Content& content) {
        const auto& tone = colorScheme();
    const auto dark = tone.background.r + tone.background.g + tone.background.b < 1.5f;
    const auto rest = tone.onSurface.opacity(dark ? .07f : .05f);
    constexpr float tint_alpha = .40f;
    const auto pigment = [](float base, float target) {
        return std::clamp((target - base * (1 - tint_alpha)) / tint_alpha, 0.f, 1.f);
    };
    const auto base = tone.surface;
    const auto panel = tone.surfaceContainer;
    const Color tint{pigment(base.r, panel.r), pigment(base.g, panel.g), pigment(base.b, panel.b), tint_alpha};
    CanvasDraw(mod, [=](Canvas& canvas, Rect box, float alpha) {
        const float blend = glass * alpha;
        if (blend > 0) {
            constexpr std::array<float, 4> round{20, 20, 20, 20};
            const auto shadow = dark ? Color{1, 1, 1, 4 / 255.f} : Color{0, 0, 0, 32 / 255.f};
            canvas.shadow({box.x, box.y + .85f, box.w, box.h}, round, 2.667f, shadow.opacity(blend));
        }
        if (glass < 1) canvas.rect(box, 20, rest.opacity((1 - glass) * alpha));
        if (blend <= 0) return;
        // The toolbar has already blurred the scrolling content beneath the pill.
        canvas.rect(box, 20, tint.opacity(blend));
        const Color stroke = dark ? Color{1, 1, 1, 1} : Color{0, 0, 0, 1};
        canvas.linearGradientStroke(box, {box.x, box.y}, {box.x, box.y + box.h},
            {{0, stroke.opacity((dark ? 6 : 17) / 255.f * blend)},
             {1, stroke.opacity((dark ? 17 : 32) / 255.f * blend)}}, 20, .4f);
    }, content, DrawTime::Content);
}

void FindLens(const m3::Modifier& mod) {
        const auto lens = LocalHazeArt.current().lens;
    if (lens.empty()) {
        Icon(IconName::Search, 24, mod.input(false), colorScheme().onSurface.opacity(.60f));
        return;
    }
    Image(lens, mod.size(24, 24).input(false), ContentScale::Fit,
        colorScheme().onSurface.opacity(.60f));
}

void FindCross(float part, const m3::Modifier& mod) {
        if (part <= .001f) return;
    const auto ink = colorScheme().onSurface;
    const auto mask = LocalHazeArt.current().cross;
    if (mask.empty()) {
        Icon(IconName::Close, 24, mod.input(false).scale(.4f + .6f * part), ink.opacity(.60f * part));
        return;
    }
    const auto art = remember("find_x_art", [ink, mask] {
        auto pixels = mask.pixels();
        for (std::size_t i = 0; i < pixels.size(); i += 4) {
            pixels[i] = std::lround(255 * ink.r);
            pixels[i + 1] = std::lround(255 * ink.g);
            pixels[i + 2] = std::lround(255 * ink.b);
        }
        return ImageBitmap(mask.width(), mask.height(), std::move(pixels));
    }, mask.identity(), ink.r, ink.g, ink.b).get();
    CanvasDraw(mod.size(24, 24).input(false), [art, part](Canvas& canvas, Rect box, float alpha) {
        const float scale = (.4f + .6f * part) / 3;
        const float w = art.width() * scale, h = art.height() * scale;
        canvas.imageTurn({box.x + (box.w - w) / 2, box.y + (box.h - h) / 2, w, h}, art,
            (1 - part) * 1.5707963f, .60f * part * alpha);
    });
}

} // namespace m3
