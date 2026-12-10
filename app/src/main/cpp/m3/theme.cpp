#include <m3/theme.hpp>
#include "cpp/scheme/scheme_tonal_spot.h"
#include <cmath>
#include <stdexcept>

namespace m3 {

Scheme colorScheme(std::uint32_t seed, bool dark, double contrast) {
    if (!std::isfinite(contrast) || contrast < -1 || contrast > 1)
        throw std::invalid_argument("Color contrast must be between -1 and 1");
    using namespace material_color_utilities;
    SchemeTonalSpot tones(Hct(seed | 0xff000000u), dark, contrast);
    Scheme result;
    result.primary = Color::hex(tones.GetPrimary());
    result.onPrimary = Color::hex(tones.GetOnPrimary());
    result.primaryContainer = Color::hex(tones.GetPrimaryContainer());
    result.onPrimaryContainer = Color::hex(tones.GetOnPrimaryContainer());
    result.secondary = Color::hex(tones.GetSecondary());
    result.secondaryContainer = Color::hex(tones.GetSecondaryContainer());
    result.onSecondaryContainer = Color::hex(tones.GetOnSecondaryContainer());
    result.surface = Color::hex(tones.GetSurface());
    result.surfaceContainer = Color::hex(tones.GetSurfaceContainer());
    result.surfaceVariant = Color::hex(tones.GetSurfaceVariant());
    result.onSurface = Color::hex(tones.GetOnSurface());
    result.onSurfaceVariant = Color::hex(tones.GetOnSurfaceVariant());
    result.outline = Color::hex(tones.GetOutline());
    result.error = Color::hex(tones.GetError());
    result.onError = Color::hex(tones.GetOnError());
    result.onSecondary = Color::hex(tones.GetOnSecondary());
    result.tertiary = Color::hex(tones.GetTertiary());
    result.onTertiary = Color::hex(tones.GetOnTertiary());
    result.tertiaryContainer = Color::hex(tones.GetTertiaryContainer());
    result.onTertiaryContainer = Color::hex(tones.GetOnTertiaryContainer());
    result.errorContainer = Color::hex(tones.GetErrorContainer());
    result.onErrorContainer = Color::hex(tones.GetOnErrorContainer());
    result.outlineVariant = Color::hex(tones.GetOutlineVariant());
    result.inverseSurface = Color::hex(tones.GetInverseSurface());
    result.inverseOnSurface = Color::hex(tones.GetInverseOnSurface());
    result.inversePrimary = Color::hex(tones.GetInversePrimary());
    result.surfaceTint = Color::hex(tones.GetSurfaceTint());
    result.surfaceContainerLowest = Color::hex(tones.GetSurfaceContainerLowest());
    result.surfaceContainerLow = Color::hex(tones.GetSurfaceContainerLow());
    result.surfaceContainerHigh = Color::hex(tones.GetSurfaceContainerHigh());
    result.surfaceContainerHighest = Color::hex(tones.GetSurfaceContainerHighest());
    result.background = Color::hex(tones.GetBackground());
    result.onBackground = Color::hex(tones.GetOnBackground());
    result.surfaceDim = Color::hex(tones.GetSurfaceDim());
    result.surfaceBright = Color::hex(tones.GetSurfaceBright());
    result.scrim = Color::hex(tones.GetScrim());
    return result;
}

Scheme rememberColorScheme(std::uint32_t seed, bool dark, double contrast, const std::string& key) {
    if (key.empty()) throw std::invalid_argument("empty palette key");
    struct Palette {
        std::uint32_t seed;
        bool dark;
        double contrast;
        Scheme colors;
    };
    auto slot = detail::remember_slot("palette:" + key, typeid(Palette), [&] {
        return std::make_shared<detail::Cell<Palette>>(Palette{seed, dark, contrast, colorScheme(seed, dark, contrast)});
    });
    auto& palette = std::static_pointer_cast<detail::Cell<Palette>>(slot.first)->value;
    if (palette.seed != seed || palette.dark != dark || palette.contrast != contrast)
        palette = {seed, dark, contrast, colorScheme(seed, dark, contrast)};
    return palette.colors;
}

} // namespace m3
