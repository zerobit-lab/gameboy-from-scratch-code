// 完成版 main — Tetris / Super Mario Land を音つきで動かす
#include <SDL2/SDL.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "gb/cartridge.hpp"
#include "gb/joypad.hpp"
#include "gb/system.hpp"

constexpr int W = 160, H = 144, SCALE = 4;

int main(int argc, char** argv) {
  if (argc < 2) {
    std::fprintf(stderr, "usage: %s <rom> [--no-audio]\n", argv[0]);
    return 1;
  }
  bool audio_enable = true;
  for (int i = 2; i < argc; ++i)
    if (std::strcmp(argv[i], "--no-audio") == 0) audio_enable = false;

  std::string rom_path = argv[1];
  gb::Cartridge cart;
  try {
    cart = gb::Cartridge::load_from_file(rom_path);
  } catch (const std::exception& e) {
    std::fprintf(stderr, "load failed: %s\n", e.what());
    return 1;
  }
  std::fprintf(stderr, "Loaded: %s\n", cart.header().title.c_str());

  // ROM さえ読めれば、あとは System が中身を組み立ててくれる。
  gb::System sys(std::move(cart));
  std::string sav = rom_path + ".sav";
  sys.load_battery(sav);

  if (SDL_Init(SDL_INIT_VIDEO) != 0) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  SDL_Window* win =
      SDL_CreateWindow("gb", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                       W * SCALE, H * SCALE, SDL_WINDOW_SHOWN);
  SDL_Renderer* ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
  SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                       SDL_TEXTUREACCESS_STREAMING, W, H);

  // 音声は開けなくても止まらず、音なしで動かす (第 16 章と同じ)
  SDL_AudioDeviceID dev = 0;
  if (audio_enable && SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
    SDL_AudioSpec want{}, got{};
    want.freq = 48000;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 1024;
    dev = SDL_OpenAudioDevice(nullptr, 0, &want, &got, 0);
  }
  if (dev)
    SDL_PauseAudioDevice(dev, 0);
  else if (audio_enable)
    std::fprintf(stderr, "audio: %s\n", SDL_GetError());

  // PC のキーを Game Boy の 8 ボタンへ割り当てる。押した / 離したの両方を
  // Joypad へ伝えるので、down フラグ 1 つで KEYDOWN と KEYUP を兼ねる。
  auto map_key = [&](SDL_Keycode k, bool down) {
    using B = gb::Joypad::Button;
    switch (k) {
      case SDLK_RIGHT:
        sys.joypad().set_button(B::Right, down);
        break;
      case SDLK_LEFT:
        sys.joypad().set_button(B::Left, down);
        break;
      case SDLK_UP:
        sys.joypad().set_button(B::Up, down);
        break;
      case SDLK_DOWN:
        sys.joypad().set_button(B::Down, down);
        break;
      case SDLK_z:
        sys.joypad().set_button(B::A, down);
        break;
      case SDLK_x:
        sys.joypad().set_button(B::B, down);
        break;
      case SDLK_RSHIFT:
        sys.joypad().set_button(B::Select, down);
        break;
      case SDLK_RETURN:
        sys.joypad().set_button(B::Start, down);
        break;
      default:
        break;
    }
  };

  // 1 秒ごとに、その 1 秒で描いたフレーム数をタイトルに出す
  Uint32 fps_start = SDL_GetTicks();
  int fps_frames = 0;

  bool running = true;
  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) running = false;
      if (e.type == SDL_KEYDOWN || e.type == SDL_KEYUP) {
        if (e.key.keysym.sym == SDLK_ESCAPE) running = false;
        map_key(e.key.keysym.sym, e.type == SDL_KEYDOWN);
      }
    }

    sys.run_one_frame();

    // 速度合わせは音に任せる。サウンドカードは 48000 サンプル/秒を淡々と
    // 消費するので、キューが溜まりすぎたら待つ——それだけで実機の 59.7fps に
    // 揃う。画面側でタイマを刻むより、音が途切れないぶん結果がいい。
    // 音を出さないとき (--no-audio など) も、APU の中に溜まり続けないよう
    // サンプルは受け取って捨てる。
    int16_t buf[4096];
    int frames = sys.apu().pull_samples(buf, 2048);
    if (dev) {
      if (frames > 0) SDL_QueueAudio(dev, buf, frames * 2 * sizeof(int16_t));
      while (SDL_GetQueuedAudioSize(dev) > 4096 * 4) SDL_Delay(1);
    } else {
      SDL_Delay(16);
    }

    SDL_UpdateTexture(tex, nullptr, sys.framebuffer(), W * 4);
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

  sys.save_battery(sav);
  if (dev) SDL_CloseAudioDevice(dev);
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
