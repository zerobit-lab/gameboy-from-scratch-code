// SM83 命令デコーダ — execute() と execute_cb()
#include <cstdio>
#include <cstdlib>

#include "gb/bus.hpp"
#include "gb/cpu.hpp"

namespace gb {

int Cpu::execute(uint8_t op) {
  // -------- 個別 --------
  switch (op) {
    case 0x00:
      return 4;  // NOP : 何もしないが 4 T-cycle は消費する

    default:
      std::fprintf(stderr, "unimplemented opcode: %02X at %04X\n", op,
                   uint16_t(pc_ - 1));
      std::abort();
  }
}

}  // namespace gb
