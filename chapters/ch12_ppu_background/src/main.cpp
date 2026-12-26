// src/main.cpp — 第 11 章の動作確認（白い画面と LY の進行）
#include <SDL2/SDL.h>

#include <cstdio>
#include <exception>

#include "gb/bus.hpp"
#include "gb/cartridge.hpp"
#include "gb/cpu.hpp"
#include "gb/joypad.hpp"
#include "gb/ppu.hpp"
#include "gb/timer.hpp"

constexpr int W = 160, H = 144, SCALE = 3;

int main(int argc, char** argv) {
  if (argc < 2) {
    std::puts("usage: gb <rom>");
    return 1;
  }
  gb::Cartridge cart;
  try {
    cart = gb::Cartridge::load_from_file(argv[1]);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "load failed: %s\n", e.what());
    return 1;
  }
  gb::Bus bus(cart);
  gb::Cpu cpu(bus);
  gb::Ppu ppu(cpu);
  gb::Timer timer(cpu);
  gb::Joypad joypad(cpu);
  bus.attach(&cpu, &ppu, nullptr, &timer, &joypad);
  cpu.reset();

  if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  SDL_Window* win =
      SDL_CreateWindow("gb", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                       W * SCALE, H * SCALE, SDL_WINDOW_SHOWN);
  SDL_Renderer* ren = SDL_CreateRenderer(
      win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_STREAMING, W, H);

  // 1 秒ごとに、その 1 秒で描いたフレーム数をタイトルに出す
  Uint32 fps_start = SDL_GetTicks();
  int fps_frames = 0;

  bool running = true;
  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) running = false;
      if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE)
        running = false;
    }

    // 1 フレームぶん進める
    while (!ppu.frame_ready()) {
      int cycles = cpu.step();
      ppu.step(cycles);
      timer.step(cycles);
    }

    SDL_UpdateTexture(tex, nullptr, ppu.framebuffer(), W * 4);
    SDL_RenderClear(ren);
    SDL_RenderCopy(ren, tex, nullptr, nullptr);
    SDL_RenderPresent(ren);

    ++fps_frames;
    Uint32 now = SDL_GetTicks();
    if (now - fps_start >= 1000) {
      char title[32];
      std::snprintf(title, sizeof title, "gb - %d fps", fps_frames);
      SDL_SetWindowTitle(win, title);
      fps_frames = 0;
      fps_start = now;
    }
  }

  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
