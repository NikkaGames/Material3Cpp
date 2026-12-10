#include "screens.hpp"

#include <array>

namespace demo {
using namespace m3;

std::uint32_t SeedColor(int index) {
    static constexpr std::array<std::uint32_t, 4> seeds{{0x6750a4, 0x006a60, 0x345ca8, 0x9b414d}};
    return seeds.at(index);
}

void SettingLabel(const std::string& title, const std::string& detail) {
    Column(Modifier{}.weight(1), [&] {
        Text(title, 16);
        Text(detail, 12, {}, colorScheme().onSurfaceVariant);
    }, 2);
}

void Cards(int count) {
    struct Entry { const char* title; const char* detail; };
    static const Entry entries[] = {
        {"Morning light", "A bright patch on the wall, a fresh day, and a moment to notice it."},
        {"First cup", "Let the kettle finish. There is no hurry to get to the next thing."},
        {"Open window", "A little fresh air can make a familiar room feel new again."},
        {"A quiet corner", "Find somewhere comfortable and leave a little space for yourself."},
        {"Fresh pages", "An empty notebook is an invitation. Start with a single thought."},
        {"Slow start", "Ease into the morning with something small and simple."},
        {"Green leaves", "Turn a plant toward the light and watch the shadows change."},
        {"One small plan", "Choose one thing that would make today feel a little brighter."},
        {"Violet hour", "The sky has a softer palette in the few minutes before night."},
        {"Jade garden", "Look for all the different greens hiding in the same small space."},
        {"Blue skies", "A clear horizon leaves plenty of room for a wandering thought."},
        {"Rose petals", "Some colors are quiet. You only need a little to change the mood."},
        {"Warm sand", "Soft edges and warm tones bring a little calm to a busy day."},
        {"Evening amber", "Catch the last light as it moves slowly across the room."},
        {"Cloud study", "Look up for a moment. The shapes will be different when you look again."},
        {"After the rain", "Fresh air, dark pavement, and a few bright reflections underfoot."},
        {"Side streets", "Take a different turn and find something you usually walk past."},
        {"River walk", "Follow the water for a while and let the city find its own rhythm."},
        {"Pocket notebook", "Keep a place for the little ideas that arrive when you are outside."},
        {"Open spaces", "A bit of sky and a longer view can put the day in perspective."},
        {"Coffee stop", "Find a table by the window and watch the world go by."},
        {"New perspective", "A familiar place can look completely different from the other side."},
        {"The scenic route", "Sometimes the longer way home is the one you needed."},
        {"Light on water", "Pause by a reflection. Even a small ripple changes the whole picture."},
        {"Soft focus", "Let the edges of the day soften. There is room to take a break."},
        {"Golden hour", "The last warm light makes even an ordinary evening feel special."},
        {"Favorite corner", "A comfortable chair, a familiar view, and nowhere else to be."},
        {"Pages to turn", "Pick up a book and let someone else choose the next adventure."},
        {"Evening playlist", "Put on something gentle and let the room settle around you."},
        {"Lights down", "A softer glow can be all it takes to change the pace."},
        {"A little stillness", "Leave a quiet moment between the last task and the end of the day."},
        {"Tomorrow can wait", "You have reached the end. Take a breath before starting again."}
    };
    const char* groups[] = {"Small beginnings", "A little color", "Out and about", "Room to unwind"};
    auto colors = colorScheme();
    for (int i = 0; i < count; ++i) {
        if (i % 8 == 0) {
            Spacer(Modifier{}.height(12));
            Text(groups[i / 8], 24, {}, inherit, FontWeight::Bold);
            Text(std::to_string(i + 1) + " - " + std::to_string(i + 8) + " of " + std::to_string(count),
                 12, {}, colors.onSurfaceVariant);
        }
        key("entry_" + std::to_string(i), [&] {
            auto saved = remember<bool>("saved", false);
            Color fill = i % 3 == 0 ? colors.primaryContainer :
                         i % 3 == 1 ? colors.secondaryContainer : colors.surfaceContainer;
            Color ink = i % 3 == 0 ? colors.onPrimaryContainer :
                        i % 3 == 1 ? colors.onSecondaryContainer : colors.onSurface;
            Card(Modifier{}.fillMaxWidth().padding(20).radius(24).background(fill)
                     .key("card_" + std::to_string(i)), [&] {
                Row(Modifier{}.fillMaxWidth(), [&] {
                    Box(Modifier{}.size(44, 44).radius(16).background(ink.opacity(.08f)).center(), [&] {
                        Text((i < 9 ? "0" : "") + std::to_string(i + 1), 14, {}, ink, FontWeight::Bold);
                    });
                    Text(entries[i].title, 20, Modifier{}.weight(1), ink, FontWeight::Bold);
                }, 12);
                Spacer(Modifier{}.height(12));
                Text(entries[i].detail, 16, {}, ink);
                Spacer(Modifier{}.height(12));
                Row(Modifier{}.fillMaxWidth(), [&] {
                    Text(saved.get() ? "Saved for later" : "Save this moment", 12, Modifier{}.weight(1), ink);
                    Checkbox(saved.get(), [saved](bool value) { saved.set(value); }, Modifier{}.key("save"));
                });
            });
        });
    }
    Spacer(Modifier{}.height(12));
    Text("You made it to the end", 22, {}, inherit, FontWeight::Bold);
    Text("Swipe back up, or stay a little longer.", 14, {}, colors.onSurfaceVariant);
}

} // namespace demo
