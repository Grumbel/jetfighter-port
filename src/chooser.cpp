// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "chooser.hpp"
#include "app_icon.h"
#include "game_data.h"
#include "game_search.hpp"
#include "platform.hpp"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace jf2 {
namespace {

constexpr int columns = 40, line_height = 12; // of characters with 8 by 8 pixels

struct Window {
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    std::vector<SDL_Gamepad *> pads;

    explicit Window(bool fullscreen) {
        SDL_SetAppMetadata("JetFighter", nullptr, "jetfighter123");
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD) ||
            !SDL_CreateWindowAndRenderer("JetFighter", 960, 720,
                                         SDL_WINDOW_RESIZABLE |
                                             (fullscreen ? SDL_WINDOW_FULLSCREEN : 0),
                                         &window, &renderer)) {
            const std::string error = SDL_GetError();
            SDL_Quit();
            throw std::runtime_error(error);
        }
        app_icon_set(window);
        SDL_SetRenderLogicalPresentation(renderer, columns * 8, columns * 6,
                                         SDL_LOGICAL_PRESENTATION_LETTERBOX);
    }
    ~Window() {
        for (SDL_Gamepad *pad : pads)
            SDL_CloseGamepad(pad);
        SDL_DestroyRenderer(renderer);
        SDL_DestroyWindow(window);
        SDL_Quit();
    }
    void text(int x, int y, const std::string &line) {
        SDL_RenderDebugText(renderer, float(x), float(y), line.c_str());
    }
};

// The chosen line, or nothing. Without lines there is only the note.
std::optional<std::size_t> show(const std::vector<std::string> &lines,
                                const std::vector<std::string> &note, bool fullscreen) {
    Window w(fullscreen);
    std::size_t at = 0;
    bool centered = true; // the stick
    for (;;) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            int step = 0;
            bool take = false;
            switch (event.type) {
            case SDL_EVENT_QUIT:
                return {};
            case SDL_EVENT_KEY_DOWN:
                switch (event.key.scancode) {
                case SDL_SCANCODE_UP:
                    step = -1;
                    break;
                case SDL_SCANCODE_DOWN:
                    step = 1;
                    break;
                case SDL_SCANCODE_RETURN:
                case SDL_SCANCODE_KP_ENTER:
                case SDL_SCANCODE_SPACE:
                    take = !event.key.repeat;
                    break;
                case SDL_SCANCODE_ESCAPE:
                    return {};
                default:
                    break;
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN: {
                SDL_ConvertEventToRenderCoordinates(w.renderer, &event);
                const int line = (int(event.button.y) - 48) / line_height;
                if (event.button.y >= 48 && std::size_t(line) < lines.size())
                    return std::size_t(line);
                break;
            }
            case SDL_EVENT_GAMEPAD_ADDED:
                if (SDL_Gamepad *const pad = SDL_OpenGamepad(event.gdevice.which))
                    w.pads.push_back(pad);
                break;
            case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                switch (event.gbutton.button) {
                case SDL_GAMEPAD_BUTTON_DPAD_UP:
                    step = -1;
                    break;
                case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
                    step = 1;
                    break;
                case SDL_GAMEPAD_BUTTON_SOUTH:
                case SDL_GAMEPAD_BUTTON_START:
                    take = true;
                    break;
                case SDL_GAMEPAD_BUTTON_EAST:
                    return {};
                default:
                    break;
                }
                break;
            case SDL_EVENT_GAMEPAD_AXIS_MOTION:
                if (event.gaxis.axis != SDL_GAMEPAD_AXIS_LEFTY)
                    break;
                if (std::abs(int(event.gaxis.value)) < 12000)
                    centered = true;
                else if (std::abs(int(event.gaxis.value)) > 20000 && centered) {
                    centered = false;
                    step = event.gaxis.value < 0 ? -1 : 1;
                }
                break;
            }
            if (take && lines.empty())
                return {};
            if (take)
                return at;
            if (step && !lines.empty())
                at = (at + lines.size() + std::size_t(step)) % lines.size();
        }
        SDL_SetRenderDrawColor(w.renderer, 12, 20, 36, 255);
        SDL_RenderClear(w.renderer);
        SDL_SetRenderDrawColor(w.renderer, 255, 200, 90, 255);
        w.text(24, 20, "JETFIGHTER");
        int y = 48;
        for (std::size_t i = 0; i < lines.size(); ++i, y += line_height) {
            if (i == at) {
                const SDL_FRect bar{16, float(y - 2), columns * 8 - 32, line_height};
                SDL_SetRenderDrawColor(w.renderer, 50, 80, 130, 255);
                SDL_RenderFillRect(w.renderer, &bar);
            }
            SDL_SetRenderDrawColor(w.renderer, 230, 235, 240, 255);
            w.text(24, y, lines[i]);
        }
        SDL_SetRenderDrawColor(w.renderer, 150, 165, 185, 255);
        for (std::size_t i = 0; i < note.size(); ++i)
            w.text(24, columns * 6 - 16 - int(note.size() - i) * line_height, note[i]);
        SDL_RenderPresent(w.renderer);
        SDL_Delay(15);
    }
}

#ifndef JF2_GLES // Handhelds have no dialog for files. The window says where to put a game.
// Asks for a folder with games, or takes one that was chosen before.
std::vector<FoundGame> ask_for_games(bool fullscreen) {
    const std::string settings = platform::config_directory().string();
    GameData wanted{};
    wanted.title = "JetFighter";
    wanted.expected = "Choose the directory of JetFighter, JetFighter II, JetFighter III or Full Burn, or one "
                      "that has several of them.";
    wanted.variable = "JETFIGHTER123_DATA";
    wanted.settings = settings.c_str();
    wanted.key = "games";
    wanted.several = true;
    wanted.fullscreen = fullscreen;
    wanted.valid = [](const char *path, void *) { return !find_games(path).empty(); };
    SDL_SetAppMetadata("JetFighter", nullptr, "jetfighter123");
    char *const found = game_data_find(&wanted, nullptr, true);
    if (!found)
        return {};
    const std::filesystem::path path = found;
    SDL_free(found);
    return find_games(path);
}
#endif

} // namespace

std::filesystem::path choose_game(bool fullscreen) {
    auto games = find_games(".");
    if (const char *const base = SDL_GetBasePath(); base && games.empty())
        games = find_games(base);
#ifndef JF2_GLES
    if (games.empty()) {
        games = ask_for_games(fullscreen);
        if (games.empty())
            return {};
    }
#endif
    if (games.size() == 1)
        return games[0].directory;
    if (games.empty()) {
        std::cerr << "jetfighter123: no JF.EXE, JF2.EXE or JF3.EXE here or next to the program\n";
        show({},
             {"No game found.", "", "Copy the folder of JetFighter,", "JetFighter II, JetFighter III or",
              "Full Burn next to this program, or", "give its path on the command line.", "", "",
              "Enter, Esc, A or B: quit"},
             fullscreen);
        return {};
    }
    constexpr std::size_t most = 11;
    games.resize(std::min(games.size(), most));
    std::vector<std::string> lines;
    for (const FoundGame &game : games) {
        std::string line = game.title;
        // Where two are the same, the folder tells them apart.
        if (std::ranges::count(games, game.title, &FoundGame::title) > 1)
            line += " (" + game.directory.filename().string() + ")";
        lines.push_back(line.substr(0, columns - 6));
    }
    const auto chosen = show(lines, {"Up, Down and Enter, or a gamepad", "Esc or B: quit"}, fullscreen);
    return chosen ? games[*chosen].directory : std::filesystem::path();
}

} // namespace jf2
