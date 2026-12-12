// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/window.h"

namespace nr {
namespace plat {

bool GlWindow::create(const char* title, int width, int height, Uint32 sdlWindowFlags, bool wantStencil,
                      std::string& error) {
    destroy();
    const int first = wantStencil ? 0 : 1;
    for (int attempt = first; attempt < 2; ++attempt) {
        const int stencil = attempt == 0 ? 8 : 0;
        SDL_GL_ResetAttributes();
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, stencil);
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

        window = SDL_CreateWindow(title, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height,
                                  SDL_WINDOW_OPENGL | sdlWindowFlags);
        if (window) {
            context = SDL_GL_CreateContext(window);
            if (context) {
                SDL_GL_MakeCurrent(window, context);
                return true;
            }
        }
        error = SDL_GetError();
        if (window) SDL_DestroyWindow(window);
        window = nullptr;
    }
    error = "no OpenGL ES 2.0 context: " + error;
    return false;
}

void GlWindow::destroy() {
    if (context) SDL_GL_DeleteContext(context);
    if (window) SDL_DestroyWindow(window);
    context = nullptr;
    window = nullptr;
}

}  // namespace plat
}  // namespace nr
