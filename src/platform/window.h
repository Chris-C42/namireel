// SPDX-License-Identifier: GPL-3.0-or-later
// An SDL window with an OpenGL ES 2.0 context, and the two ways to run an App in one.
#pragma once

#include <string>

#include <SDL.h>

#include "app/app.h"
#include "platform/options.h"

namespace nr {
namespace plat {

struct GlWindow {
    SDL_Window* window = nullptr;
    SDL_GLContext context = nullptr;

    // Asks for an ES 2.0 context with an 8-bit stencil buffer and settles for none if the
    // display has no such configuration (the Canvas then draws off-screen). With
    // wantStencil false it asks for none from the start, as --force-fbo does.
    bool create(const char* title, int width, int height, Uint32 sdlWindowFlags, bool wantStencil,
                std::string& error);
    void destroy();
};

// Reports a failure the user has to see: on stderr, and in a message box when the program
// has no console to write to (set by platformMain).
void reportError(const std::string& message);
void setErrorBoxes(bool on);

// The interactive application: window, sound, keyboard and controllers. Returns an exit code.
int runLive(const Options& options, const AppConfig& config);

// The scripted headless run (--script). Returns an exit code.
int runScript(const Options& options, const AppConfig& config);

}  // namespace plat
}  // namespace nr
