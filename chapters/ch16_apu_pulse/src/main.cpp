// src/main.cpp — 第 16 章の動作確認（矩形波 2ch を鳴らす）
#include <SDL2/SDL.h>

#include <cstdio>
#include <exception>

#include "gb/apu.hpp"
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
  gb::Apu apu;
  gb::Timer timer(cpu);
  gb::Joypad joypad(cpu);
  bus.attach(&cpu, &ppu, &apu, &timer, &joypad);
  cpu.reset();
  apu.reset();

  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  SDL_Window* win =
      SDL_CreateWindow("gb", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                       W * SCALE, H * SCALE, SDL_WINDOW_SHOWN);
  SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
  SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_STREAMING, W, H);

  SDL_AudioSpec want{}, got{};
  want.freq = 48000;
  want.format = AUDIO_S16SYS;
  want.channels = 2;
  want.samples = 1024;
  SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
  SDL_PauseAudioDevice(dev, 0);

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

    while (!ppu.frame_ready()) {
      int t = cpu.step();
      ppu.step(t);
      apu.step(t);
      timer.step(t);
    }

    int16_t buf[4096];
    int frames = apu.pull_samples(buf, 2048);
    if (frames > 0) SDL_QueueAudio(dev, buf, frames * 2 * sizeof(int16_t));
    // 音バッファが溜まりすぎたら少し待つ（オーディオ同期）
    while (SDL_GetQueuedAudioSize(dev) > 4096 * 4) SDL_Delay(1);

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

  SDL_CloseAudioDevice(dev);
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
