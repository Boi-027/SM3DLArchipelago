// Archipelago for Super Mario 3D Land Recompiled: client, game hooks, message feed, chat and tracker.
#pragma once

#include "frontend/frontend.h"
#include "recomp.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <vector>

namespace ap {

void startup();        // first thing in main(): reads what the relaunch passed on
bool active();         // this process runs an Archipelago save
void attach(SDL_Window *window);

// The "Archipelago" menu.
enum MenuItem { MenuConnect, MenuChat, MenuFeed, MenuTracker, MenuItems };
const wchar_t *menu_label(int item);
bool menu_checked(int item);
void menu_command(int item);

bool event(const SDL_Event &event);       // true: the chat box used it
void filter_input(frontend::Input &input); // chat typing and input traps
bool needs_redraw();
void draw(SDL_Renderer *renderer, float width, float height);
// Puts Archipelago's logo on the Star Medal icon and in the title's logo, as the O of MARIO, whichever size they were drawn at.
// hash: sm3dl::texture_hash of the game's own texture; rgba: rows top-down, as both textures are stored.
void paint(uint64_t hash, uint32_t width, uint32_t height, std::vector<uint8_t> &rgba);

} // namespace ap

extern "C" {
extern bool sm3dl_ap_active;
int sm3dl_ap_enter(Ctx *ctx, uint32_t addr); // nonzero: the guest function was replaced
}
