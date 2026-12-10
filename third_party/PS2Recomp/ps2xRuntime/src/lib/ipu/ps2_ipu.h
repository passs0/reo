// PS2 IPU (image processing unit: MPEG-2 macroblock decoder) for PS2Recomp.
// Internal to ps2_memory.cpp: registers 0x10002000..0x1000203C, FIFOs 0x10007000/0x10007010,
// DMA channel 3 (FROM_IPU, 0x1000B000) and channel 4 (TO_IPU, 0x1000B400).
#pragma once
#include <cstdint>
#include <functional>

namespace ps2_ipu
{
    // Host hooks provided by PS2Memory. Called with the IO register mutex held.
    struct Host
    {
        std::function<uint32_t(uint32_t)> readIo;            // DMA channel registers
        std::function<void(uint32_t, uint32_t)> writeIo;
        std::function<uint8_t *(uint32_t, uint32_t)> mem;     // guest addr (RAM or SPR) -> host ptr, size
        std::function<void(uint32_t)> dmaComplete;            // channel 3/4 finished (D_STAT + IRQ)
    };

    void setHost(const Host &host);
    bool isIpuRegister(uint32_t address);
    uint32_t read32(uint32_t address);
    void write32(uint32_t address, uint32_t value);
    // CHCR STR set on channel 3 (0x1000B000) or 4 (0x1000B400).
    void dmaKick(uint32_t channelBase);
}
