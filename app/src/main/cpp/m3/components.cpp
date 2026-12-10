#include <m3/components.hpp>

namespace m3 {
namespace {

bool no_shape(const Modifier& mod) {
    return mod.corner < 0 && mod.radii[0] < 0;
}

Modifier shape(const Modifier& mod, float radius) {
    return no_shape(mod) ? mod.radius(radius) : mod;
}

Modifier spacing(const Modifier& mod, float horizontal, float vertical = 0) {
    return mod.pad_set ? mod : mod.padding(horizontal, vertical);
}

ButtonColors button_ink(Color fill, Color ink, Color outline = {0, 0, 0, 0}) {
    return {fill, ink, outline};
}

Content chip_body(const Content& label, const Content& leading, const Content& trailing,
                  float height = 32) {
    return [=] {
        Row(Modifier{}.height(height), [&] {
            if (leading) {
                Box(Modifier{}.size(18, 24).center(), leading);
                Spacer(Modifier{}.width(8));
            }
            if (label) Row(Modifier{}.key("label"), label);
            if (trailing) {
                Spacer(Modifier{}.width(8));
                trailing();
            }
        });
    };
}

void chip(ButtonKind kind, ButtonColors colors, Action click, const Content& label,
          const Modifier& modifier, const Content& leading, const Content& trailing,
          bool enabled) {
    auto mod = shape(spacing(modifier, leading ? 8.f : 16.f), 8)
        .minSize(48, 48).visualHeight(32);
    if (mod.req_h < 0 && !mod.fill_h) mod = mod.height(48);
    Button(std::move(click), mod, chip_body(label, leading, trailing, trailing ? 48.f : 32.f),
           kind, enabled, colors);
}

Modifier icon_mod(const Modifier& modifier) {
    auto mod = shape(spacing(modifier, 0), 20).minSize(48, 48).visualSize(40, 40);
    if (mod.req_w < 0 && !mod.fill_w) mod = mod.width(48);
    if (mod.req_h < 0 && !mod.fill_h) mod = mod.height(48);
    return mod;
}

Action toggle(bool checked, const std::function<void(bool)>& change) {
    return [checked, change] { if (change) change(!checked); };
}

void icon_btn(IconName icon, Action click, const Modifier& modifier,
              ButtonKind kind, bool enabled, ButtonColors colors = {}) {
    Button(std::move(click), icon_mod(modifier), [icon] { Icon(icon); }, kind, enabled, colors);
}

} // namespace

void ElevatedButton(Action click, const Modifier& modifier, const Content& content, bool enabled) {
    auto colors = colorScheme();
    Button(std::move(click), modifier.elevation(enabled ? 1.f : 0.f), content,
           ButtonKind::Filled, enabled, button_ink(colors.surfaceContainerLow, colors.primary));
}

void FilledTonalButton(Action click, const Modifier& modifier, const Content& content, bool enabled) {
    Button(std::move(click), modifier, content, ButtonKind::Tonal, enabled);
}

void OutlinedButton(Action click, const Modifier& modifier, const Content& content, bool enabled) {
    Button(std::move(click), modifier, content, ButtonKind::Outlined, enabled);
}

void TextButton(Action click, const Modifier& modifier, const Content& content, bool enabled) {
    Button(std::move(click), spacing(modifier, 12), content, ButtonKind::Text, enabled);
}

void ElevatedCard(const Modifier& modifier, const Content& content) {
    auto colors = colorScheme();
    auto mod = shape(modifier, 12);
    if (mod.fill.a < 0) mod = mod.background(colors.surfaceContainerLow);
    if (mod.ink.a < 0) mod = mod.contentColor(colors.onSurface);
    Card(mod.elevation(1), content);
}

void OutlinedCard(const Modifier& modifier, const Content& content) {
    auto colors = colorScheme();
    auto mod = shape(modifier, 12);
    if (mod.fill.a < 0) mod = mod.background(colors.surface);
    if (mod.ink.a < 0) mod = mod.contentColor(colors.onSurface);
    if (mod.stroke_width <= 0) mod = mod.border(colors.outlineVariant);
    Card(mod, content);
}

void ElevatedCard(Action click, const Modifier& modifier, const Content& content, bool enabled) {
    ElevatedCard(modifier.clickable(std::move(click), enabled), content);
}

void OutlinedCard(Action click, const Modifier& modifier, const Content& content, bool enabled) {
    OutlinedCard(modifier.clickable(std::move(click), enabled), content);
}

void AssistChip(Action click, const Content& label, const Modifier& modifier,
                const Content& leading, bool enabled) {
    auto colors = colorScheme();
    Content icon;
    if (leading) icon = [=] {
        Box(Modifier{}.contentColor(enabled ? colors.primary : colors.onSurface.opacity(.38f)), leading);
    };
    chip(ButtonKind::Outlined, button_ink({0, 0, 0, 0}, colors.onSurface, colors.outlineVariant),
         std::move(click), label, modifier, icon, {}, enabled);
}

void SuggestionChip(Action click, const Content& label, const Modifier& modifier,
                    const Content& leading, bool enabled) {
    auto colors = colorScheme();
    chip(ButtonKind::Outlined, button_ink({0, 0, 0, 0}, colors.onSurfaceVariant, colors.outlineVariant),
         std::move(click), label, modifier, leading, {}, enabled);
}

void FilterChip(bool selected, Action click, const Content& label,
                const Modifier& modifier, const Content& leading, bool enabled) {
    auto colors = colorScheme();
    Content mark = leading;
    if (selected && !mark) mark = [] { Icon(IconName::Check, 18); };
    auto style = selected ? button_ink(colors.secondaryContainer, colors.onSecondaryContainer) :
        button_ink({0, 0, 0, 0}, colors.onSurfaceVariant, colors.outlineVariant);
    style.state = selected;
    chip(selected ? ButtonKind::Tonal : ButtonKind::Outlined, style,
         std::move(click), label, modifier, mark, {}, enabled);
}

void InputChip(const std::string& label, Action click, Action remove,
               const Modifier& modifier, bool enabled) {
    auto colors = colorScheme();
    Content trailing;
    if (remove) trailing = [remove, enabled] {
        Button(remove, Modifier{}.size(48, 48).padding(0, 0).visualSize(32, 32)
                                .radius(16).key("remove"), [] {
            Icon(IconName::Close, 18);
        }, ButtonKind::Text, enabled,
           button_ink({0, 0, 0, 0}, colorScheme().onSurfaceVariant));
    };
    chip(ButtonKind::Outlined,
         button_ink({0, 0, 0, 0}, colors.onSurfaceVariant, colors.outlineVariant),
         std::move(click), [label] { Text(label, 14); }, modifier, {}, trailing, enabled);
}

void FilledIconButton(IconName icon, Action click, const Modifier& modifier, bool enabled) {
    icon_btn(icon, std::move(click), modifier, ButtonKind::Filled, enabled);
}

void FilledTonalIconButton(IconName icon, Action click, const Modifier& modifier, bool enabled) {
    icon_btn(icon, std::move(click), modifier, ButtonKind::Tonal, enabled);
}

void OutlinedIconButton(IconName icon, Action click, const Modifier& modifier, bool enabled) {
    auto colors = colorScheme();
    icon_btn(icon, std::move(click), modifier, ButtonKind::Outlined, enabled,
             button_ink({0, 0, 0, 0}, colors.onSurfaceVariant, colors.outlineVariant));
}

void IconToggleButton(bool checked, std::function<void(bool)> change, IconName icon,
                      const Modifier& modifier, bool enabled) {
    auto colors = colorScheme();
    auto style = button_ink({0, 0, 0, 0}, checked ? colors.primary : colors.onSurfaceVariant);
    style.state = checked;
    icon_btn(icon, toggle(checked, change), modifier, ButtonKind::Text, enabled,
             style);
}

void FilledIconToggleButton(bool checked, std::function<void(bool)> change, IconName icon,
                            const Modifier& modifier, bool enabled) {
    auto colors = colorScheme();
    auto style = checked ? button_ink(colors.primary, colors.onPrimary) :
        button_ink(colors.surfaceContainerHighest, colors.primary);
    style.state = checked;
    icon_btn(icon, toggle(checked, change), modifier, ButtonKind::Filled, enabled,
             style);
}

void FilledTonalIconToggleButton(bool checked, std::function<void(bool)> change, IconName icon,
                                 const Modifier& modifier, bool enabled) {
    auto colors = colorScheme();
    auto style = checked ? button_ink(colors.secondaryContainer, colors.onSecondaryContainer) :
        button_ink(colors.surfaceContainerHighest, colors.onSurfaceVariant);
    style.state = checked;
    icon_btn(icon, toggle(checked, change), modifier, ButtonKind::Tonal, enabled,
             style);
}

void OutlinedIconToggleButton(bool checked, std::function<void(bool)> change, IconName icon,
                              const Modifier& modifier, bool enabled) {
    auto colors = colorScheme();
    auto style = checked ? button_ink(colors.inverseSurface, colors.inverseOnSurface) :
        button_ink({0, 0, 0, 0}, colors.onSurfaceVariant, colors.outlineVariant);
    style.state = checked;
    icon_btn(icon, toggle(checked, change), modifier,
             checked ? ButtonKind::Filled : ButtonKind::Outlined, enabled,
             style);
}

void FloatingActionButton(Action click, IconName icon, const Modifier& modifier,
                          FabSize size, bool enabled) {
    float side = size == FabSize::Small ? 40.f : size == FabSize::Large ? 96.f : 56.f;
    float corner = size == FabSize::Small ? 12.f : size == FabSize::Large ? 28.f : 16.f;
    auto colors = colorScheme();
    auto mod = shape(spacing(modifier, 0), corner).minSize(48, 48).visualSize(side, side);
    if (mod.req_w < 0 && !mod.fill_w) mod = mod.width(std::max(48.f, side));
    if (mod.req_h < 0 && !mod.fill_h) mod = mod.height(std::max(48.f, side));
    Button(std::move(click), mod.elevation(enabled ? 6.f : 0.f), [icon, size] {
        Icon(icon, size == FabSize::Large ? 32.f : 24.f);
    }, ButtonKind::Filled, enabled, button_ink(colors.primaryContainer, colors.onPrimaryContainer));
}

void SmallFloatingActionButton(Action click, IconName icon, const Modifier& modifier, bool enabled) {
    FloatingActionButton(std::move(click), icon, modifier, FabSize::Small, enabled);
}

void LargeFloatingActionButton(Action click, IconName icon, const Modifier& modifier, bool enabled) {
    FloatingActionButton(std::move(click), icon, modifier, FabSize::Large, enabled);
}

void ExtendedFloatingActionButton(Action click, const Content& label,
                                  const Modifier& modifier, const Content& leading, bool enabled) {
    auto colors = colorScheme();
    auto mod = shape(spacing(modifier, 16), 16).minSize(80, 56).visualHeight(56);
    if (mod.req_h < 0 && !mod.fill_h) mod = mod.height(56);
    Button(std::move(click), mod.elevation(enabled ? 6.f : 0.f), [=] {
        Row(Modifier{}.height(56), [&] {
            if (leading) {
                Box(Modifier{}.size(24, 24).center(), leading);
                Spacer(Modifier{}.width(12));
            }
            if (label) Row(Modifier{}.key("label"), label);
        });
    }, ButtonKind::Filled, enabled, button_ink(colors.primaryContainer, colors.onPrimaryContainer));
}

void ListItem(const Content& headline, const Modifier& modifier, const Content& supporting,
              const Content& leading, const Content& trailing, Color container,
              const Content& overline) {
    auto colors = colorScheme();
    if (container.a < 0) container = colors.surface;
    auto mod = modifier.fillMaxWidth().background(container);
    if (mod.ink.a < 0) mod = mod.contentColor(colors.onSurface);
    detail::list_layout(mod, [&] {
        if (leading) Box(Modifier{}.contentColor(colors.onSurfaceVariant).key("leading"), leading);
        if (headline) Box(Modifier{}.key("headline"), [&] {
            ProvideTextStyle({16, 24, FontWeight::Normal}, headline);
        });
        if (supporting) Box(Modifier{}.contentColor(colors.onSurfaceVariant).key("support"), [&] {
            ProvideTextStyle({14, 20, FontWeight::Normal}, supporting);
        });
        if (overline) Box(Modifier{}.contentColor(colors.onSurfaceVariant).key("overline"), [&] {
            ProvideTextStyle({12, 16, FontWeight::Normal}, overline);
        });
        if (trailing) Box(Modifier{}.contentColor(colors.onSurfaceVariant).key("trailing"), [&] {
            ProvideTextStyle({11, 16, FontWeight::Normal}, trailing);
        });
    });
}

void SegmentedButtonRow(const Modifier& modifier, const Content& content) {
    Row(modifier.minSize(0, 48), content, -1);
}

void SegmentedButton(bool selected, Action click, const Content& label,
                     const Modifier& modifier, const Content& icon, bool enabled,
                     SegmentedButtonPosition position) {
    auto colors = colorScheme();
    auto style = button_ink(selected ? colors.secondaryContainer : Color{0, 0, 0, 0},
                            selected ? colors.onSecondaryContainer : colors.onSurface, colors.outline);
    style.state = selected;
    auto mod = spacing(modifier, 12).minSize(48, 48).visualHeight(40);
    if (no_shape(mod)) {
        float left = position == SegmentedButtonPosition::First || position == SegmentedButtonPosition::Only ? 20.f : 0.f;
        float right = position == SegmentedButtonPosition::Last || position == SegmentedButtonPosition::Only ? 20.f : 0.f;
        mod = mod.corners(left, right, right, left);
    }
    Content mark = selected ? Content{[] { Icon(IconName::Check, 18); }} : icon;
    Button(std::move(click), mod, chip_body(label, mark, {}, 40), ButtonKind::Outlined, enabled, style);
}

void BottomAppBar(const Modifier& modifier, const Content& actions, const Content& fab) {
    auto colors = colorScheme();
    auto mod = modifier.fillMaxWidth().height(80);
    if (mod.fill.a < 0) mod = mod.background(colors.surfaceContainer);
    if (mod.ink.a < 0) mod = mod.contentColor(colors.onSurfaceVariant);
    Surface(mod, [&] {
        Row(Modifier{}.fillMaxSize().padding(4, 0), [&] {
            Row(Modifier{}.weight(1).height(80).key("actions"), actions);
            if (fab) {
                Spacer(Modifier{}.width(12));
                Box(Modifier{}.height(80).padding(12, 0).center().key("fab"), fab);
            }
        });
    });
}

void Snackbar(const Content& content, const Modifier& modifier, const Content& action,
              const Content& dismiss, bool new_line, SnackbarDuration duration, Action onDismiss) {
    auto colors = colorScheme();
    auto mod = shape(modifier, 4).fillMaxWidth().minSize(0, 48);
    if (mod.fill.a < 0) mod = mod.background(colors.inverseSurface);
    if (mod.ink.a < 0) mod = mod.contentColor(colors.inverseOnSurface);
    double timeout = duration == SnackbarDuration::Short ? 4 :
                     duration == SnackbarDuration::Long ? 10 : -1;
    detail::snack_layer(mod.elevation(6), [&] {
        Column(Modifier{}.fillMaxWidth().minSize(0, 48).padding(16, 0), [&] {
            Row(Modifier{}.fillMaxWidth().minSize(0, 48), [&] {
                Box(Modifier{}.weight(1).padding(0, 12).key("text"), content);
                if (action && !new_line) {
                    Spacer(Modifier{}.width(8));
                    Box(Modifier{}.contentColor(colors.inversePrimary).key("action"), action);
                }
                if (dismiss) {
                    Spacer(Modifier{}.width(8));
                    Box(Modifier{}.contentColor(colors.inverseOnSurface).key("dismiss"), dismiss);
                }
            });
            if (action && new_line) {
                Row(Modifier{}.fillMaxWidth().height(48).key("action_row"), [&] {
                    Spacer(Modifier{}.weight(1));
                    Box(Modifier{}.contentColor(colors.inversePrimary).key("action"), action);
                });
            }
        });
    }, timeout, std::move(onDismiss));
}

void NavigationRail(const Modifier& modifier, const Content& content, const Content& header) {
    auto colors = colorScheme();
    auto mod = modifier;
    if (mod.req_w < 0 && !mod.fill_w) mod = mod.width(80);
    if (mod.req_h < 0) mod.fill_h = true;
    if (mod.fill.a < 0) mod = mod.background(colors.surface);
    if (mod.ink.a < 0) mod = mod.contentColor(colors.onSurfaceVariant);
    Surface(mod, [&] {
        Column(Modifier{}.fillMaxSize().padding(0, 4).center(), [&] {
            if (header) {
                Box(Modifier{}.fillMaxWidth().minSize(0, 56).center().key("header"), header);
                Spacer(Modifier{}.height(8));
            }
            Column(Modifier{}.fillMaxWidth().center().key("items"), content, 4);
        });
    });
}

void NavigationRailItem(bool selected, IconName icon, const std::string& label, Action click,
                        const Modifier& modifier, bool enabled) {
    auto colors = colorScheme();
    bool labeled = !label.empty();
    auto mod = shape(modifier, labeled ? 16.f : 28.f).minSize(80, 80)
                    .visualSize(56, labeled ? 32.f : 56.f).visualOffset(0, labeled ? -14.f : 0.f)
                    .clickable(std::move(click), enabled);
    if (mod.req_w < 0 && !mod.fill_w) mod = mod.width(80);
    if (mod.req_h < 0 && !mod.fill_h) mod = mod.height(80);
    Box(mod, [&] {
        float phase = std::clamp(animateFloatAsState(selected ? 1.f : 0.f,
                                                  "rail_mark", SpringSpec{1000, 1}), 0.f, 1.f);
        Color ink = animateColorAsState(selected ? colors.onSecondaryContainer : colors.onSurfaceVariant,
                                       "rail_ink", .15f);
        if (!enabled) ink = colors.onSurface.opacity(.38f);
        Box(Modifier{}.fillMaxWidth().height(labeled ? 52.f : 80.f).center(), [&] {
            Box(Modifier{}.size(56 * phase, labeled ? 32.f : 56.f).radius(labeled ? 16.f : 28.f)
                          .background(colors.secondaryContainer)
                          .alpha(enabled ? phase : phase * .38f), {});
            Icon(icon, 24, {}, ink);
        });
        if (labeled) {
            Color label_ink = animateColorAsState(selected ? colors.onSurface : colors.onSurfaceVariant,
                                                 "rail_label", .15f);
            Box(Modifier{}.fillMaxWidth().height(20).offset(0, 46).center(), [&] {
                Text(label, 12, {}, enabled ? label_ink : colors.onSurface.opacity(.38f),
                     selected ? FontWeight::Bold : FontWeight::Normal);
            });
        }
    });
}

void AlertDialog(Action onDismiss, const Content& confirm, const Modifier& modifier,
                 const Content& title, const Content& text,
                 const Content& dismiss, const Content& icon) {
    auto colors = colorScheme();
    auto mod = shape(spacing(modifier, 24, 24), 28);
    if (mod.fill.a < 0) mod = mod.background(colors.surfaceContainerHigh);
    if (mod.ink.a < 0) mod = mod.contentColor(colors.onSurface);
    auto portal = Modifier{}.offset(mod.shift_x, mod.shift_y);
    if (!modifier.tag.empty()) portal = portal.key(modifier.tag + "_dialog");
    mod.shift_x = mod.shift_y = 0.f;
    Dialog(std::move(onDismiss), portal, [&] {
        Card(mod, [&] {
            if (icon) {
                Box(Modifier{}.fillMaxWidth().center().contentColor(colors.secondary).key("icon"), icon);
                Spacer(Modifier{}.height(16));
            }
            if (title) {
                auto heading = Modifier{}.fillMaxWidth().contentColor(colors.onSurface).key("title");
                if (icon) heading = heading.center();
                Box(heading, title);
                if (text) Spacer(Modifier{}.height(16));
            }
            if (text) Box(Modifier{}.fillMaxWidth().contentColor(colors.onSurfaceVariant).key("text"), text);
            Spacer(Modifier{}.height(24));
            Row(Modifier{}.fillMaxWidth().key("actions"), [&] {
                Spacer(Modifier{}.weight(1));
                if (dismiss) Box(Modifier{}.contentColor(colors.primary).key("dismiss"), dismiss);
                if (confirm) Box(Modifier{}.contentColor(colors.primary).key("confirm"), confirm);
            }, 8);
        });
    });
}

void DropdownMenuItem(const Content& text, Action click, const Modifier& modifier,
                      const Content& leading, const Content& trailing, bool enabled) {
    auto colors = colorScheme();
    auto mod = spacing(modifier, 12).fillMaxWidth().minSize(112, 48).visualHeight(48)
                      .contentColor(enabled ? colors.onSurface : colors.onSurface.opacity(.38f))
                      .clickable(std::move(click), enabled);
    Box(mod, [&] {
        Row(Modifier{}.fillMaxWidth().minSize(0, 48), [&] {
            if (leading) {
                Box(Modifier{}.size(24, 24).contentColor(enabled ? colors.onSurfaceVariant : colors.onSurface.opacity(.38f))
                              .center().key("leading"), leading);
                Spacer(Modifier{}.width(12));
            }
            Box(Modifier{}.weight(1).key("text"), text);
            if (trailing) {
                Spacer(Modifier{}.width(12));
                Box(Modifier{}.contentColor(enabled ? colors.onSurfaceVariant : colors.onSurface.opacity(.38f))
                              .key("trailing"), trailing);
            }
        });
    });
}

} // namespace m3
