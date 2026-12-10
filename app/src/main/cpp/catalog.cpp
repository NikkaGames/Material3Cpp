#include "screens.hpp"

#include <m3/components.hpp>

namespace demo {
using namespace m3;

void ComponentsScreen(const ScrollState& scroll, bool reduce) {
    auto count = remember<int>("component_count", 3);
    auto checked = remember<bool>("component_checked", true);
    auto selected = remember<bool>("component_filter", false);
    auto segment = remember<int>("component_segment", 0);
    auto radio = remember<int>("component_radio", 0);
    auto progress = remember<float>("component_progress", .68f);
    auto chip_on = remember<bool>("component_chip", true);
    auto loading = remember<bool>("loading", false);
    auto enabled = remember<bool>("controls", true);
    auto liked = remember<bool>("favorite", false);
    auto saved = remember<bool>("snackbar", false);
    auto field_text = remember<std::string>("field_text", "");
    auto tab = remember<int>("catalog_tab", 0);
    auto rail = remember<int>("catalog_rail", 0);
    auto dialog = remember<bool>("dialog", false);
    auto menu = remember<bool>("menu", false);
    auto sheet = remember<bool>("sheet", false);
    auto colors = colorScheme();
    auto tap = [count] { count.set(count.get() < 999 ? count.get() + 1 : 0); };
    bool wide = windowSize().w >= 600;

    Column(Modifier{}.fillMaxSize().verticalScroll(scroll).key("components_scroll")
                       .padding(20, 16), [&] {
        auto heading = [&](const std::string& title) {
            Spacer(Modifier{}.height(12));
            Text(title, 20, {}, inherit, FontWeight::Bold);
        };
        Text("Material components", 28, {}, inherit, FontWeight::Bold);
        Text("Touch, choose, and make it yours.", 16, {}, colors.onSurfaceVariant);

        heading("Text input");
        TextFieldOptions field_options;
        field_options.label = "Message";
        field_options.placeholder = "Write a message";
        field_options.padding_x = 16;
        field_options.padding_y = 16;
        field_options.motion = !reduce;
        BasicTextField(field_text.get(), [field_text](std::string value) {
            field_text.set(std::move(value));
        }, Modifier{}.fillMaxWidth().key("component_text_field"), field_options);

        heading("Buttons");
        Row(Modifier{}.fillMaxWidth(), [&] {
            Button(tap, Modifier{}.weight(1).key("filled"), [] {
                Text("Filled", 14, {}, inherit, FontWeight::Bold);
            });
            FilledTonalButton(tap, Modifier{}.weight(1).key("tonal"), [] {
                Text("Tonal", 14, {}, inherit, FontWeight::Bold);
            });
            if (wide) {
                ElevatedButton(tap, Modifier{}.weight(1).key("elevated"), [] {
                    Text("Elevated", 14, {}, inherit, FontWeight::Bold);
                });
            }
        }, 8);
        Row(Modifier{}.fillMaxWidth(), [&] {
            OutlinedButton(tap, Modifier{}.weight(1).key("outlined"), [] {
                Text("Outlined", 14, {}, inherit, FontWeight::Bold);
            });
            TextButton(tap, Modifier{}.weight(1).key("text"), [] {
                Text("Text", 14, {}, inherit, FontWeight::Bold);
            });
        }, 8);
        Row(Modifier{}.fillMaxWidth(), [&] {
            if (!wide) {
                ElevatedButton(tap, Modifier{}.weight(1).key("elevated"), [] {
                    Text("Elevated", 14, {}, inherit, FontWeight::Bold);
                });
            }
            Button(tap, Modifier{}.weight(1).key("disabled_button"), [] {
                Text("Disabled", 14, {}, inherit, FontWeight::Bold);
            }, ButtonKind::Filled, false);
        }, 8);
        Text("Button taps: " + std::to_string(count.get()), 14, {}, colors.onSurfaceVariant);

        heading("Icon buttons");
        Row(Modifier{}.fillMaxWidth(), [&] {
            IconButton(IconName::Add, tap, Modifier{}.key("icon_standard"));
            FilledIconButton(IconName::Add, tap, Modifier{}.key("icon_filled"));
            FilledTonalIconToggleButton(liked.get(), [liked](bool value) { liked.set(value); },
                                       IconName::Favorite, Modifier{}.key("icon_tonal"));
            OutlinedIconButton(IconName::MoreVert, tap, Modifier{}.key("icon_outlined"));
            IconButton(IconName::Add, tap, Modifier{}.key("icon_disabled"), false);
        }, 8);
        Text(liked.get() ? "Added to favorites" : "Tap the heart to save a favorite", 14,
             {}, colors.onSurfaceVariant);

        heading("Chips");
        Row(Modifier{}.fillMaxWidth(), [&] {
            AssistChip(tap, [] { Text("Assist", 14); }, Modifier{}.key("assist"),
                       [] { Icon(IconName::Add, 18); });
            SuggestionChip(tap, [] { Text("Suggest", 14); }, Modifier{}.key("suggest"));
        }, 8);
        Row(Modifier{}.fillMaxWidth(), [&] {
            FilterChip(selected.get(), [selected] { selected.set(!selected.get()); },
                       [] { Text("Filter", 14); }, Modifier{}.key("filter"));
            if (chip_on.get()) {
                InputChip("Design", tap, [chip_on] { chip_on.set(false); }, Modifier{}.key("input"));
            } else {
                AssistChip([chip_on] { chip_on.set(true); }, [] { Text("Add tag", 14); },
                           Modifier{}.key("restore_chip"), [] { Icon(IconName::Add, 18); });
            }
        }, 8);
        SuggestionChip(tap, [] { Text("Unavailable", 14); }, Modifier{}.key("chip_disabled"), {}, false);

        heading("Selection");
        Row(Modifier{}.fillMaxWidth(), [&] {
            for (int i = 0; i < 2; ++i) {
                auto choose = [radio, i] { radio.set(i); };
                Row(Modifier{}.weight(1).clickable(choose).key("option_" + std::to_string(i)), [&, i] {
                    RadioButton(radio.get() == i, choose, Modifier{}.key("radio_" + std::to_string(i)));
                    Text(i == 0 ? "Day" : "Night", 14);
                }, 4);
            }
        }, 8);
        Row(Modifier{}.fillMaxWidth()
                .clickable([checked] { checked.set(!checked.get()); }, enabled.get()).key("check_row"), [&] {
            Checkbox(checked.get(), [checked](bool value) { checked.set(value); },
                     Modifier{}.key("check"), enabled.get());
            Text(checked.get() ? "Keep this selection" : "Make a selection", 16, Modifier{}.weight(1));
        }, 8);
        Row(Modifier{}.fillMaxWidth(), [&] {
            Text("Enable controls", 16, Modifier{}.weight(1));
            Switch(enabled.get(), [enabled](bool value) { enabled.set(value); }, Modifier{}.key("enable_controls"));
        }, 8);
        Row(Modifier{}.fillMaxWidth(), [&] {
            Text("Disabled states", 14, Modifier{}.weight(1), colors.onSurfaceVariant);
            RadioButton(true, tap, Modifier{}.key("radio_disabled"), false);
            Checkbox(true, [checked](bool value) { checked.set(value); }, Modifier{}.key("check_disabled"), false);
            Switch(true, [enabled](bool value) { enabled.set(value); }, Modifier{}.key("switch_disabled"), false);
        }, 4);
        SegmentedButtonRow(Modifier{}.fillMaxWidth().key("segment_row"), [&] {
            const char* labels[] = {"One", "Two", "Three"};
            for (int i = 0; i < 3; ++i) {
                auto pos = i == 0 ? SegmentedButtonPosition::First :
                           i == 2 ? SegmentedButtonPosition::Last : SegmentedButtonPosition::Middle;
                SegmentedButton(segment.get() == i, [segment, i] { segment.set(i); },
                    [label = std::string(labels[i])] { Text(label, 14); },
                    Modifier{}.weight(1).key("segment_" + std::to_string(i)), {}, enabled.get(), pos);
            }
        });

        heading("Progress");
        Row(Modifier{}.fillMaxWidth(), [&] {
            Text("Progress", 16, Modifier{}.weight(1));
            Text(std::to_string(static_cast<int>(progress.get() * 100)) + "%", 14, {}, colors.primary);
        });
        Slider(progress.get(), [progress](float value) { progress.set(value); },
               Modifier{}.fillMaxWidth().key("progress_slider"), 0, 1, enabled.get());
        LinearProgressIndicator(progress.get(), Modifier{}.fillMaxWidth().key("linear_progress"));
        Spacer(Modifier{}.height(8));
        Row(Modifier{}.fillMaxWidth(), [&] {
            CircularProgressIndicator(progress.get(), Modifier{}.key("circular_determinate"));
            Text("Loading", 16, Modifier{}.weight(1));
            Switch(loading.get(), [loading](bool value) { loading.set(value); }, Modifier{}.key("loading"));
        }, 16);
        if (loading.get()) {
            Row(Modifier{}.fillMaxWidth(), [] {
                CircularProgressIndicator(-1, Modifier{}.key("circular_indeterminate"));
                LinearProgressIndicator(-1, Modifier{}.weight(1).key("linear_indeterminate"));
            }, 24);
        }

        heading("Badges");
        Row(Modifier{}.fillMaxWidth().padding(4, 8), [&] {
            BadgedBox([tap] {
                FilledTonalIconButton(IconName::Widgets, tap, Modifier{}.key("badge_button"));
            }, [count] { Badge(count.get() > 99 ? "99+" : std::to_string(count.get())); },
               Modifier{}.key("badged_box"));
            Spacer(Modifier{}.width(12));
            BadgedBox([] { Icon(IconName::Home, 24); }, [] { Badge(); }, Modifier{}.key("dot_badge"));
            Text("Something new", 14, Modifier{}.weight(1), colors.onSurfaceVariant);
        }, 16);

        heading("Floating action buttons");
        Row(Modifier{}.fillMaxWidth(), [&] {
            SmallFloatingActionButton(tap, IconName::Add, Modifier{}.key("fab_small"));
            FloatingActionButton(tap, IconName::Add, Modifier{}.key("fab"));
            LargeFloatingActionButton(tap, IconName::Add, Modifier{}.key("fab_large"));
        }, 20);
        ExtendedFloatingActionButton(tap, [] {
            Text("Create something", 14, {}, inherit, FontWeight::Bold);
        }, Modifier{}.key("extended_fab"), [] { Icon(IconName::Add, 24); });

        heading("Dialogs and menus");
        Row(Modifier{}.fillMaxWidth(), [&] {
            OutlinedButton([dialog] { dialog.set(true); }, Modifier{}.weight(1).key("dialog_button"), [] {
                Text("Dialog", 14);
            });
            OutlinedButton([menu] { menu.set(true); }, Modifier{}.weight(1).key("menu_button"), [] {
                Text("Menu", 14);
            });
            OutlinedButton([sheet] { sheet.set(true); }, Modifier{}.weight(1).key("sheet_button"), [] {
                Text("Sheet", 14);
            });
        }, 8);

        heading("Cards");
        Card(Modifier{}.fillMaxWidth().padding(16).key("filled_card"), [&] {
            Text("Filled card", 18, {}, inherit, FontWeight::Bold);
            Spacer(Modifier{}.height(4));
            Text("A quiet space for related content.", 14, {}, colors.onSurfaceVariant);
        });
        ElevatedCard(Modifier{}.fillMaxWidth().padding(16).key("elevated_card"), [&] {
            Text("Elevated card", 18, {}, inherit, FontWeight::Bold);
            Spacer(Modifier{}.height(4));
            Text("A little lift from the surface below.", 14, {}, colors.onSurfaceVariant);
        });
        OutlinedCard(Modifier{}.fillMaxWidth().padding(16).key("outlined_card"), [&] {
            Text("Outlined card", 18, {}, inherit, FontWeight::Bold);
            Spacer(Modifier{}.height(4));
            Text("A clear boundary with a lighter touch.", 14, {}, colors.onSurfaceVariant);
        });

        heading("Lists");
        Column(Modifier{}.fillMaxWidth().key("list_group"), [&] {
            auto divider = [&] {
                Row(Modifier{}.fillMaxWidth(), [&] {
                    Spacer(Modifier{}.width(56));
                    Divider(Modifier{}.weight(1));
                });
            };
            ListItem([] { Text("Your collection"); }, Modifier{}.key("list_single"), {},
                     [] { Icon(IconName::Widgets); },
                     [tap] { IconButton(IconName::MoreVert, tap, Modifier{}.key("list_action")); });
            divider();
            ListItem([] { Text("A favorite place"); }, Modifier{}.key("list_double"),
                     [] { Text("Somewhere to come back to"); },
                     [] { Icon(IconName::Home); },
                     [liked] {
                         IconToggleButton(liked.get(), [liked](bool value) { liked.set(value); },
                                          IconName::Favorite, Modifier{}.key("list_favorite"));
                     });
            divider();
            ListItem([] { Text("A new perspective"); }, Modifier{}.key("list_triple"),
                     [] { Text("A little room to see the familiar in a different light."); },
                     [] { Icon(IconName::Light); }, {}, inherit,
                     [] { Text("EXPLORE"); });
        });

        heading("Tabs");
        TabRow(Modifier{}.fillMaxWidth().key("tabs"), [&] {
            const char* labels[] = {"Overview", "Saved", "More"};
            for (int i = 0; i < 3; ++i) {
                Tab(tab.get() == i, [tab, i] { tab.set(i); },
                    [label = std::string(labels[i])] { Text(label, 14); },
                    Modifier{}.weight(1).key("tab_" + std::to_string(i)));
            }
        });
        Surface(Modifier{}.fillMaxWidth().padding(16).background(colors.surfaceContainerLow)
                          .key("tab_content"), [&] {
            const char* titles[] = {"All your ideas", "Kept for later", "Room for more"};
            const char* detail[] = {"Every small beginning has a place here.",
                                    "The things you would like to return to.",
                                    "A little space for whatever comes next."};
            Column(Modifier{}.fillMaxWidth(), [&] {
                Text(titles[tab.get()], 18, {}, inherit, FontWeight::Bold);
                Text(detail[tab.get()], 14, {}, colors.onSurfaceVariant);
            }, 4);
        });

        heading("Navigation rail");
        Surface(Modifier{}.fillMaxWidth().height(288).border(colors.outlineVariant)
                          .key("rail_preview"), [&] {
            Row(Modifier{}.fillMaxSize(), [&] {
                NavigationRail(Modifier{}.height(288).key("rail"), [&] {
                    NavigationRailItem(rail.get() == 0, IconName::Home, "Home",
                        [rail] { rail.set(0); }, Modifier{}.key("rail_home"));
                    NavigationRailItem(rail.get() == 1, IconName::Favorite, "Saved",
                        [rail] { rail.set(1); }, Modifier{}.key("rail_saved"));
                }, [tap] {
                    SmallFloatingActionButton(tap, IconName::Add, Modifier{}.key("rail_add"));
                });
                Column(Modifier{}.weight(1).height(288).padding(16), [&] {
                    Spacer(Modifier{}.weight(1));
                    Text(rail.get() == 0 ? "Welcome home" : "Your favorites", 20,
                         {}, inherit, FontWeight::Bold);
                    Text(rail.get() == 0 ? "A familiar place to start something new." :
                                          "A collection of things worth keeping.",
                         14, {}, colors.onSurfaceVariant);
                    Spacer(Modifier{}.weight(1));
                }, 8);
            });
        });

        heading("Messages and bars");
        OutlinedButton([saved] { saved.set(true); }, Modifier{}.key("show_snackbar"), [] {
            Text("Show snackbar", 14, {}, inherit, FontWeight::Bold);
        });
        if (saved.get()) {
            Snackbar([] { Text("Saved for later", 14); }, Modifier{}.fillMaxWidth().key("snackbar"), [saved] {
                TextButton([saved] { saved.set(false); },
                           Modifier{}.key("snackbar_undo").contentColor(colorScheme().inversePrimary), [] {
                    Text("Undo", 14, {}, inherit, FontWeight::Bold);
                });
            }, [saved] {
                IconButton(IconName::Close, [saved] { saved.set(false); }, Modifier{}.key("snackbar_dismiss"));
            }, false, SnackbarDuration::Short, [saved] { saved.set(false); });
        }
        BottomAppBar(Modifier{}.fillMaxWidth().key("bottom_app_bar"), [tap, liked] {
            IconButton(IconName::Home, tap, Modifier{}.key("bar_home"));
            IconToggleButton(liked.get(), [liked](bool value) { liked.set(value); },
                             IconName::Favorite, Modifier{}.key("bar_favorite"));
        }, [tap] { FloatingActionButton(tap, IconName::Add, Modifier{}.key("bar_fab")); });
        Spacer(Modifier{}.height(12));
    }, 12);

    if (dialog.get()) {
        AlertDialog([dialog] { dialog.set(false); }, [dialog, liked, saved] {
            TextButton([dialog, liked, saved] {
                liked.set(true); saved.set(true); dialog.set(false);
            }, Modifier{}.key("dialog_confirm"), [] {
                Text("Save", 14, {}, inherit, FontWeight::Bold);
            });
        }, Modifier{}.key("alert_dialog"), [] { Text("Keep this moment?", 24); }, [] {
            Text("Add it to your favorites so you can come back whenever you like.", 14);
        }, [dialog] {
            TextButton([dialog] { dialog.set(false); }, Modifier{}.key("dialog_cancel"), [] {
                Text("Cancel", 14, {}, inherit, FontWeight::Bold);
            });
        }, [] { Icon(IconName::Favorite, 24); });
    }
    DropdownMenu(menu.get(), [menu] { menu.set(false); }, Modifier{}.width(224).key("dropdown"), [&] {
        DropdownMenuItem([] { Text("Save for later", 14); }, [menu, liked, saved] {
            liked.set(true); saved.set(true); menu.set(false);
        }, Modifier{}.key("menu_save"), [] { Icon(IconName::Favorite, 24); });
        DropdownMenuItem([] { Text("Remove tag", 14); }, [menu, chip_on] {
            chip_on.set(false); menu.set(false);
        }, Modifier{}.key("menu_remove"), [] { Icon(IconName::Close, 24); }, {}, chip_on.get());
        Divider();
        DropdownMenuItem([] { Text("Reset taps", 14); }, [menu, count] {
            count.set(0); menu.set(false);
        }, Modifier{}.key("menu_reset"));
    }, "menu_button");
    if (sheet.get()) {
        ModalBottomSheet([sheet] { sheet.set(false); }, Modifier{}.key("bottom_sheet"), [&] {
            Column(Modifier{}.fillMaxWidth().padding(24), [&] {
                Text("Make a little room", 24, {}, inherit, FontWeight::Bold);
                Text("Keep your favorites close, and leave space for something new.", 16,
                     {}, colors.onSurfaceVariant);
                Row(Modifier{}.fillMaxWidth().clickable([liked] { liked.set(!liked.get()); })
                              .key("sheet_favorite_row"), [&] {
                    Icon(IconName::Favorite, 24);
                    Text("Save to favorites", 16, Modifier{}.weight(1));
                    Checkbox(liked.get(), [liked](bool value) { liked.set(value); },
                             Modifier{}.key("sheet_favorite"));
                }, 12);
                FilledTonalButton([sheet] { sheet.set(false); }, Modifier{}.fillMaxWidth().key("sheet_done"), [] {
                    Text("Done", 14, {}, inherit, FontWeight::Bold);
                });
            }, 16);
        });
    }
}

} // namespace demo
