#pragma once

#include <m3/ui.hpp>

namespace m3 {

enum class FabSize { Small, Regular, Large };
enum class SegmentedButtonPosition { First, Middle, Last, Only };
enum class SnackbarDuration { Short, Long, Indefinite };

void ElevatedButton(Action click, const Modifier& modifier, const Content& content, bool enabled = true);
void FilledTonalButton(Action click, const Modifier& modifier, const Content& content, bool enabled = true);
void OutlinedButton(Action click, const Modifier& modifier, const Content& content, bool enabled = true);
void TextButton(Action click, const Modifier& modifier, const Content& content, bool enabled = true);

void ElevatedCard(const Modifier& modifier, const Content& content);
void OutlinedCard(const Modifier& modifier, const Content& content);
void ElevatedCard(Action click, const Modifier& modifier, const Content& content, bool enabled = true);
void OutlinedCard(Action click, const Modifier& modifier, const Content& content, bool enabled = true);

void AssistChip(Action click, const Content& label, const Modifier& modifier = {},
                const Content& leading = {}, bool enabled = true);
void SuggestionChip(Action click, const Content& label, const Modifier& modifier = {},
                    const Content& leading = {}, bool enabled = true);
void FilterChip(bool selected, Action click, const Content& label,
                const Modifier& modifier = {}, const Content& leading = {}, bool enabled = true);
void InputChip(const std::string& label, Action click, Action remove,
               const Modifier& modifier = {}, bool enabled = true);

void FilledIconButton(IconName icon, Action click, const Modifier& modifier = {}, bool enabled = true);
void FilledTonalIconButton(IconName icon, Action click, const Modifier& modifier = {}, bool enabled = true);
void OutlinedIconButton(IconName icon, Action click, const Modifier& modifier = {}, bool enabled = true);
void IconToggleButton(bool checked, std::function<void(bool)> change, IconName icon,
                      const Modifier& modifier = {}, bool enabled = true);
void FilledIconToggleButton(bool checked, std::function<void(bool)> change, IconName icon,
                            const Modifier& modifier = {}, bool enabled = true);
void FilledTonalIconToggleButton(bool checked, std::function<void(bool)> change, IconName icon,
                                 const Modifier& modifier = {}, bool enabled = true);
void OutlinedIconToggleButton(bool checked, std::function<void(bool)> change, IconName icon,
                              const Modifier& modifier = {}, bool enabled = true);

void FloatingActionButton(Action click, IconName icon,
                          const Modifier& modifier = {}, FabSize size = FabSize::Regular,
                          bool enabled = true);
void ExtendedFloatingActionButton(Action click, const Content& label,
                                  const Modifier& modifier = {}, const Content& leading = {},
                                  bool enabled = true);
void SmallFloatingActionButton(Action click, IconName icon,
                               const Modifier& modifier = {}, bool enabled = true);
void LargeFloatingActionButton(Action click, IconName icon,
                               const Modifier& modifier = {}, bool enabled = true);

void ListItem(const Content& headline, const Modifier& modifier = {},
              const Content& supporting = {}, const Content& leading = {},
              const Content& trailing = {}, Color container = {0, 0, 0, -1},
              const Content& overline = {});
void SegmentedButtonRow(const Modifier& modifier, const Content& content);
void SegmentedButton(bool selected, Action click, const Content& label,
                     const Modifier& modifier = {}, const Content& icon = {}, bool enabled = true,
                     SegmentedButtonPosition position = SegmentedButtonPosition::Only);
void BottomAppBar(const Modifier& modifier, const Content& actions, const Content& fab = {});
// Floats above the Scaffold bottom slot; onDismiss runs when the timeout expires.
void Snackbar(const Content& content, const Modifier& modifier = {}, const Content& action = {},
              const Content& dismiss = {}, bool new_line = false,
              SnackbarDuration duration = SnackbarDuration::Short, Action onDismiss = {});
void TabRow(const Modifier& modifier, const Content& content);
void Tab(bool selected, Action click, const Content& text, const Modifier& modifier = {},
         const Content& icon = {}, bool enabled = true);
void NavigationRail(const Modifier& modifier, const Content& content, const Content& header = {});
void NavigationRailItem(bool selected, IconName icon, const std::string& label, Action click,
                        const Modifier& modifier = {}, bool enabled = true);
void AlertDialog(Action onDismiss, const Content& confirm, const Modifier& modifier = {},
                 const Content& title = {}, const Content& text = {},
                 const Content& dismiss = {}, const Content& icon = {});
void DropdownMenuItem(const Content& text, Action click, const Modifier& modifier = {},
                      const Content& leading = {}, const Content& trailing = {}, bool enabled = true);

} // namespace m3
