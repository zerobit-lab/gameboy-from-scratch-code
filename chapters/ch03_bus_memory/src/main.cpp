// src/main.cpp
#include <SDL2/SDL.h>

#include <array>
#include <cstdint>
#include <cstdio>

constexpr int GB_W = 160;
constexpr int GB_H = 144;
constexpr int SCALE = 3;

int main(int /*argc*/, char** /*argv*/) {
  if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }

  SDL_Window* window =
      SDL_CreateWindow("gb", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                       GB_W * SCALE, GB_H * SCALE, SDL_WINDOW_SHOWN);

  SDL_Renderer* renderer = SDL_CreateRenderer(
      window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);

  SDL_Texture* texture =
      SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                        SDL_TEXTUREACCESS_STREAMING, GB_W, GB_H);

  // 1 ピクセル = 0xAARRGGBB の 32bit
  std::array<uint32_t, GB_W * GB_H> framebuffer{};
  framebuffer.fill(0xFF000000);  // 全画面まっくろ

  bool running = true;
  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) running = false;
      if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE)
        running = false;
    }

    SDL_UpdateTexture(texture, nullptr, framebuffer.data(),
                      GB_W * sizeof(uint32_t));
    SDL_RenderClear(renderer);
    SDL_RenderCopy(renderer, texture, nullptr, nullptr);
    SDL_RenderPresent(renderer);
  }

  SDL_DestroyTexture(texture);
  SDL_DestroyRenderer(renderer);
  SDL_DestroyWindow(window);
  SDL_Quit();
  return 0;
}
