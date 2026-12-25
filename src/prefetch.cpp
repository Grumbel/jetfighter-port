// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "prefetch.hpp"
#include <array>
#include <cstring>
#include <stdexcept>
#include <string>
#include <unicorn/unicorn.h>

namespace jf2 {
namespace {

constexpr unsigned queue_bytes = 16;
constexpr std::uint16_t rom = 0xf000, stubs = 0x1000, stub_size = 16;
constexpr std::uint16_t psp = 0x2000;

bool is_prefix(std::uint8_t byte) {
    switch (byte) {
    case 0x26:
    case 0x2e:
    case 0x36:
    case 0x3e:
    case 0x64:
    case 0x65:
    case 0x66:
    case 0x67:
    case 0xf0:
    case 0xf2:
    case 0xf3:
        return true;
    default:
        return false;
    }
}

// How many bytes this instruction occupies. 0: not a real-mode encoding we
// accept. Operand-size and address-size prefixes are honored.
std::size_t instruction_length(std::span<const std::uint8_t> bytes) {
    std::size_t i = 0;
    bool operand32 = false, address32 = false;
    while (i < bytes.size() && is_prefix(bytes[i])) {
        if (bytes[i] == 0x66)
            operand32 = !operand32;
        else if (bytes[i] == 0x67)
            address32 = !address32;
        ++i;
    }
    if (i >= bytes.size())
        return 0;
    const auto operand = operand32 ? 4u : 2u;
    const std::uint8_t op = bytes[i++];

    auto need = [&](std::size_t n) { return i + n <= bytes.size(); };
    auto modrm = [&]() -> int {
        if (i >= bytes.size())
            return -1;
        const std::uint8_t m = bytes[i++];
        unsigned extra = 0;
        if (address32) {
            const bool sib = (m & 7) == 4 && (m >> 6) != 3;
            if ((m >> 6) == 0 && (m & 7) == 5)
                extra = 4;
            else if ((m >> 6) == 1)
                extra = 1;
            else if ((m >> 6) == 2)
                extra = 4;
            if (sib) {
                if (i >= bytes.size())
                    return -1;
                const std::uint8_t s = bytes[i++];
                if ((m >> 6) == 0 && (s & 7) == 5)
                    extra = 4;
            }
        } else {
            const unsigned mod = m >> 6, rm = m & 7;
            if (mod == 1)
                extra = 1;
            else if (mod == 2 || (mod == 0 && rm == 6))
                extra = 2;
        }
        if (!need(extra))
            return -1;
        i += extra;
        return m;
    };

    auto finish = [&](bool has_modrm, unsigned immediate, int group = -1) -> std::size_t {
        int mode = 0;
        if (has_modrm) {
            mode = modrm();
            if (mode < 0)
                return 0;
        }
        if (group == 0xf6 && ((mode >> 3) & 7) == 0)
            immediate = 1;
        else if (group == 0xf7 && ((mode >> 3) & 7) == 0)
            immediate = operand;
        if (!need(immediate))
            return 0;
        i += immediate;
        return i;
    };

    if (op == 0x0f) {
        if (i >= bytes.size())
            return 0;
        const std::uint8_t second = bytes[i++];
        if (second >= 0x80 && second <= 0x8f)
            return finish(false, operand);
        if (second >= 0x90 && second <= 0x9f)
            return finish(true, 0);
        switch (second) {
        case 0x00:
        case 0x01:
        case 0x02:
        case 0x03:
        case 0xa3:
        case 0xab:
        case 0xaf:
        case 0xb3:
        case 0xb6:
        case 0xb7:
        case 0xbb:
        case 0xbc:
        case 0xbd:
            return finish(true, 0);
        case 0xa4:
        case 0xac:
        case 0xba:
            return finish(true, 1);
        case 0xa5:
        case 0xad:
            return finish(true, 0);
        case 0xa0:
        case 0xa1:
        case 0xa2:
        case 0xa8:
        case 0xa9:
            return i;
        default:
            return 0;
        }
    }

    if (op <= 0x3f) {
        const unsigned column = op & 7;
        if (column < 4)
            return finish(true, 0);
        if (column == 4)
            return finish(false, 1);
        if (column == 5)
            return finish(false, operand);
        return i;
    }
    switch (op) {
    case 0x62:
    case 0x63:
    case 0x84:
    case 0x85:
    case 0x86:
    case 0x87:
    case 0x88:
    case 0x89:
    case 0x8a:
    case 0x8b:
    case 0x8c:
    case 0x8d:
    case 0x8e:
    case 0x8f:
    case 0xc4:
    case 0xc5:
    case 0xd0:
    case 0xd1:
    case 0xd2:
    case 0xd3:
    case 0xd8:
    case 0xd9:
    case 0xda:
    case 0xdb:
    case 0xdc:
    case 0xdd:
    case 0xde:
    case 0xdf:
    case 0xfe:
    case 0xff:
        return finish(true, 0);
    case 0x69:
    case 0xc7:
        return finish(true, operand);
    case 0x6b:
    case 0x80:
    case 0x82:
    case 0x83:
    case 0xc0:
    case 0xc1:
    case 0xc6:
        return finish(true, 1);
    case 0x81:
        return finish(true, operand);
    case 0xf6:
        return finish(true, 0, 0xf6);
    case 0xf7:
        return finish(true, 0, 0xf7);
    case 0x68:
    case 0xa9:
    case 0xe8:
    case 0xe9:
        return finish(false, operand);
    case 0x6a:
    case 0x70:
    case 0x71:
    case 0x72:
    case 0x73:
    case 0x74:
    case 0x75:
    case 0x76:
    case 0x77:
    case 0x78:
    case 0x79:
    case 0x7a:
    case 0x7b:
    case 0x7c:
    case 0x7d:
    case 0x7e:
    case 0x7f:
    case 0xa8:
    case 0xcd:
    case 0xd4:
    case 0xd5:
    case 0xe0:
    case 0xe1:
    case 0xe2:
    case 0xe3:
    case 0xe4:
    case 0xe5:
    case 0xe6:
    case 0xe7:
    case 0xeb:
        return finish(false, 1);
    case 0xa0:
    case 0xa1:
    case 0xa2:
    case 0xa3:
        return finish(false, address32 ? 4u : 2u);
    case 0xb0:
    case 0xb1:
    case 0xb2:
    case 0xb3:
    case 0xb4:
    case 0xb5:
    case 0xb6:
    case 0xb7:
        return finish(false, 1);
    case 0xb8:
    case 0xb9:
    case 0xba:
    case 0xbb:
    case 0xbc:
    case 0xbd:
    case 0xbe:
    case 0xbf:
        return finish(false, operand);
    case 0xc2:
    case 0xca:
        return finish(false, 2);
    case 0xc8:
        return finish(false, 3);
    case 0x9a:
    case 0xea:
        return finish(false, operand32 ? 6u : 4u);
    case 0x40:
    case 0x41:
    case 0x42:
    case 0x43:
    case 0x44:
    case 0x45:
    case 0x46:
    case 0x47:
    case 0x48:
    case 0x49:
    case 0x4a:
    case 0x4b:
    case 0x4c:
    case 0x4d:
    case 0x4e:
    case 0x4f:
    case 0x50:
    case 0x51:
    case 0x52:
    case 0x53:
    case 0x54:
    case 0x55:
    case 0x56:
    case 0x57:
    case 0x58:
    case 0x59:
    case 0x5a:
    case 0x5b:
    case 0x5c:
    case 0x5d:
    case 0x5e:
    case 0x5f:
    case 0x60:
    case 0x61:
    case 0x6c:
    case 0x6d:
    case 0x6e:
    case 0x6f:
    case 0x90:
    case 0x91:
    case 0x92:
    case 0x93:
    case 0x94:
    case 0x95:
    case 0x96:
    case 0x97:
    case 0x98:
    case 0x99:
    case 0x9b:
    case 0x9c:
    case 0x9d:
    case 0x9e:
    case 0x9f:
    case 0xa4:
    case 0xa5:
    case 0xa6:
    case 0xa7:
    case 0xaa:
    case 0xab:
    case 0xac:
    case 0xad:
    case 0xae:
    case 0xaf:
    case 0xc3:
    case 0xc9:
    case 0xcb:
    case 0xcc:
    case 0xce:
    case 0xcf:
    case 0xd6:
    case 0xd7:
    case 0xec:
    case 0xed:
    case 0xee:
    case 0xef:
    case 0xf4:
    case 0xf5:
    case 0xf8:
    case 0xf9:
    case 0xfa:
    case 0xfb:
    case 0xfc:
    case 0xfd:
        return i;
    default:
        return 0;
    }
}

bool invalidates_queue(std::span<const std::uint8_t> raw) {
    std::size_t i = 0;
    while (i < raw.size() && is_prefix(raw[i]))
        ++i;
    if (i >= raw.size())
        return false;
    if (raw[i] == 0x0f)
        return true;
    const std::uint8_t op = raw[i];
    if (op >= 0x70 && op <= 0x7f)
        return true;
    switch (op) {
    case 0x9a:
    case 0xc2:
    case 0xc3:
    case 0xc8:
    case 0xc9:
    case 0xca:
    case 0xcb:
    case 0xcc:
    case 0xcd:
    case 0xce:
    case 0xcf:
    case 0xe0:
    case 0xe1:
    case 0xe2:
    case 0xe3:
    case 0xe8:
    case 0xe9:
    case 0xea:
    case 0xeb:
    case 0xff:
        return true;
    default:
        return false;
    }
}

// opcode, segment-override register or -1, rep (0 none, 1 z, 2 nz), 32-bit.
struct StringOp {
    std::uint8_t opcode = 0;
    int segment = -1;
    int rep = 0;
    bool wide = false;
    explicit operator bool() const { return opcode != 0; }
};

StringOp string_op(std::span<const std::uint8_t> raw) {
    StringOp out;
    std::size_t i = 0;
    while (i < raw.size() && is_prefix(raw[i])) {
        switch (raw[i]) {
        case 0x26:
            out.segment = UC_X86_REG_ES;
            break;
        case 0x2e:
            out.segment = UC_X86_REG_CS;
            break;
        case 0x36:
            out.segment = UC_X86_REG_SS;
            break;
        case 0x3e:
            out.segment = UC_X86_REG_DS;
            break;
        case 0xf3:
            out.rep = 1;
            break;
        case 0xf2:
            out.rep = 2;
            break;
        case 0x66:
            out.wide = true;
            break;
        default:
            break;
        }
        ++i;
    }
    // A8 and A9 are CMP immediate, not string operations.
    if (i < raw.size() && raw[i] >= 0xa4 && raw[i] <= 0xaf && raw[i] != 0xa8 && raw[i] != 0xa9)
        out.opcode = raw[i];
    else
        out = {};
    return out;
}

struct Queue {
    bool valid = false;
    std::uint32_t start = 0;
    std::array<std::uint8_t, queue_bytes> buf{};

    void invalidate() { valid = false; }

    template <class Read> std::uint8_t fetch(std::uint32_t at, Read read) {
        if (valid && start <= at && at < start + queue_bytes) {
            const std::uint8_t temp = buf[at - start];
            const std::uint32_t next = at + 1;
            if (start + queue_bytes - 4 <= next && next < start + queue_bytes) {
                const unsigned remaining = start + queue_bytes - next;
                std::array<std::uint8_t, queue_bytes> slid{};
                for (unsigned n = 0; n < remaining; ++n)
                    slid[n] = buf[next - start + n];
                for (unsigned n = remaining; n < queue_bytes; ++n)
                    slid[n] = read((next + n) & 0xfffff);
                buf = slid;
                start = next;
            }
            valid = true;
            return temp;
        }
        for (unsigned n = 0; n < queue_bytes; ++n)
            buf[n] = read((at + n) & 0xfffff);
        start = at;
        valid = true;
        return buf[0];
    }
};

struct Guest {
    uc_engine *cpu = nullptr;
    std::vector<std::pair<std::uint32_t, int>> writes;
    bool ignore_writes = false;

    std::uint16_t reg(int id) const {
        std::uint16_t value = 0;
        uc_reg_read(cpu, id, &value);
        return value;
    }
    void reg(int id, std::uint16_t value) { uc_reg_write(cpu, id, &value); }
    std::uint32_t eflags() const {
        std::uint32_t value = 0;
        uc_reg_read(cpu, UC_X86_REG_EFLAGS, &value);
        return value;
    }
    void eflags(std::uint32_t value) { uc_reg_write(cpu, UC_X86_REG_EFLAGS, &value); }
    std::uint8_t read8(std::uint32_t at) const {
        std::uint8_t value = 0;
        uc_mem_read(cpu, at & 0xfffff, &value, 1);
        return value;
    }
    std::uint16_t read16(std::uint32_t at) const {
        return std::uint16_t(read8(at) | (read8(at + 1) << 8));
    }
    void write8(std::uint32_t at, std::uint8_t value) {
        uc_mem_write(cpu, at & 0xfffff, &value, 1);
    }
    void write16(std::uint32_t at, std::uint16_t value) {
        write8(at, std::uint8_t(value));
        write8(at + 1, std::uint8_t(value >> 8));
    }
    void push(std::uint16_t value) {
        const std::uint16_t sp = reg(UC_X86_REG_SP) - 2;
        reg(UC_X86_REG_SP, sp);
        write16((std::uint32_t(reg(UC_X86_REG_SS)) << 4) + sp, value);
    }
};

void on_write(uc_engine *, uc_mem_type, std::uint64_t address, int size, std::int64_t, void *user) {
    auto &guest = *static_cast<Guest *>(user);
    if (!guest.ignore_writes)
        guest.writes.emplace_back(std::uint32_t(address), size);
}

void on_interrupt(uc_engine *, std::uint32_t number, void *user) {
    auto &guest = *static_cast<Guest *>(user);
    const auto cs = guest.reg(UC_X86_REG_CS);
    const auto ip = guest.reg(UC_X86_REG_IP);
    // The stub in the ROM executes the same INT. Falling through reaches IRET.
    if (cs == rom && ip == stubs + number * stub_size + 2)
        return;
    const auto flags = guest.eflags();
    guest.push(std::uint16_t(flags));
    guest.push(cs);
    guest.push(ip);
    guest.eflags(flags & ~0x300u);
    guest.reg(UC_X86_REG_IP, guest.read16(number * 4));
    guest.reg(UC_X86_REG_CS, guest.read16(number * 4 + 2));
}

std::string hex_bytes(std::span<const std::uint8_t> bytes) {
    std::string out;
    for (const auto byte : bytes) {
        constexpr char digits[] = "0123456789abcdef";
        out += ' ';
        out += digits[byte >> 4];
        out += digits[byte & 15];
    }
    return out;
}

} // namespace

std::optional<std::vector<std::uint8_t>>
decrypt_prefetch_stub(std::span<const std::uint8_t> image) {
    if (image.size() < 3 || image[0] != 0xeb || image[1] != 0x33 || image[2] != 0x90)
        return std::nullopt;

    uc_engine *cpu = nullptr;
    if (uc_open(UC_ARCH_X86, UC_MODE_16, &cpu) != UC_ERR_OK)
        throw std::runtime_error("Unicorn: cannot open a prefetch CPU");
    struct Close {
        uc_engine *cpu;
        ~Close() { uc_close(cpu); }
    } close{cpu};

    if (uc_mem_map(cpu, 0, 0x110000, UC_PROT_ALL) != UC_ERR_OK)
        throw std::runtime_error("Unicorn: cannot map the prefetch machine");
    Guest guest;
    guest.cpu = cpu;

    auto read8 = [&](std::uint32_t at) { return guest.read8(at); };
    for (unsigned n = 0; n < 256; ++n) {
        const std::uint8_t code[]{0xcd, std::uint8_t(n), 0xcf};
        const bool empty = (n >= 0x60 && n < 0x70) || n >= 0x78;
        const unsigned offset = stubs + n * stub_size;
        uc_mem_write(cpu, (rom << 4) + offset, code, sizeof code);
        if (empty) {
            guest.write16(n * 4, 0);
            guest.write16(n * 4 + 2, 0);
        } else {
            guest.write16(n * 4, std::uint16_t(offset));
            guest.write16(n * 4 + 2, rom);
        }
    }

    const std::uint32_t base = (std::uint32_t(psp) << 4) + 0x100;
    uc_mem_write(cpu, base, image.data(), image.size());
    const std::uint8_t psp_bytes[2]{0xcd, 0x20};
    uc_mem_write(cpu, psp << 4, psp_bytes, sizeof psp_bytes);
    guest.reg(UC_X86_REG_CS, psp);
    guest.reg(UC_X86_REG_DS, psp);
    guest.reg(UC_X86_REG_ES, psp);
    guest.reg(UC_X86_REG_SS, psp);
    guest.reg(UC_X86_REG_IP, 0x100);
    guest.reg(UC_X86_REG_SP, 0xfffe);
    guest.reg(UC_X86_REG_CX, 0x00ff);
    guest.reg(UC_X86_REG_DX, psp);
    guest.eflags(0x7202);
    guest.write16((std::uint32_t(psp) << 4) + 0xfffe, 0);

    uc_hook intr = 0, writes = 0;
    uc_hook_add(cpu, &intr, UC_HOOK_INTR, reinterpret_cast<void *>(on_interrupt), &guest, 1, 0);
    uc_hook_add(cpu, &writes, UC_HOOK_MEM_WRITE, reinterpret_cast<void *>(on_write), &guest, 1, 0);

    Queue queue;
    bool invalidate_next = false;
    for (unsigned step = 0; step < 2000000; ++step) {
        if (invalidate_next) {
            queue.invalidate();
            invalidate_next = false;
        }
        const auto cs = guest.reg(UC_X86_REG_CS);
        const auto ip = guest.reg(UC_X86_REG_IP);
        std::uint32_t at = (std::uint32_t(cs) << 4) + ip;
        at &= 0xfffff;
        Queue trial = queue;
        std::array<std::uint8_t, 15> peeked{};
        std::uint32_t scan = at;
        for (auto &byte : peeked) {
            byte = trial.fetch(scan, read8);
            scan = (scan + 1) & 0xfffff;
        }
        const auto length = instruction_length(peeked);
        if (!length || length > peeked.size())
            throw std::runtime_error("prefetch stub has an unknown instruction at " +
                                     std::to_string(cs) + ":" + std::to_string(ip) +
                                     hex_bytes(peeked));
        std::vector<std::uint8_t> raw(length);
        for (std::size_t n = 0; n < length; ++n) {
            raw[n] = queue.fetch(at, read8);
            at = (at + 1) & 0xfffff;
        }
        invalidate_next = invalidates_queue(raw);

        const std::uint32_t start = ((std::uint32_t(cs) << 4) + ip) & 0xfffff;
        std::vector<std::uint8_t> memory(length);
        uc_mem_read(cpu, start, memory.data(), length);
        const auto op = string_op(raw);
        if (op) {
            if (op.wide)
                throw std::runtime_error("prefetch stub uses a 32-bit string instruction");
            const unsigned width = (op.opcode & 1) ? 2u : 1u;
            const int direction = (guest.eflags() & 0x400) ? -int(width) : int(width);
            const int src_reg = op.segment >= 0 ? op.segment : UC_X86_REG_DS;
            const auto src_seg = guest.reg(src_reg);
            const auto es = guest.reg(UC_X86_REG_ES);
            unsigned count = op.rep ? guest.reg(UC_X86_REG_CX) : 1;
            auto si = guest.reg(UC_X86_REG_SI);
            auto di = guest.reg(UC_X86_REG_DI);
            const auto ax = guest.reg(UC_X86_REG_AX);
            bool zero = guest.eflags() & 0x40;
            const bool compares = op.opcode == 0xa6 || op.opcode == 0xa7 || op.opcode == 0xae ||
                                  op.opcode == 0xaf;
            const bool movs = op.opcode <= 0xa5;
            const bool stos = op.opcode == 0xaa || op.opcode == 0xab;
            const bool lods = op.opcode == 0xac || op.opcode == 0xad;
            auto repeat_done = [&] { return op.rep && compares && ((op.rep == 1) != zero); };
            while (count && !repeat_done()) {
                --count;
                const std::uint32_t src = ((std::uint32_t(src_seg) << 4) + si) & 0xfffff;
                const std::uint32_t dst = ((std::uint32_t(es) << 4) + di) & 0xfffff;
                if (movs) {
                    if (width == 1)
                        guest.write8(dst, guest.read8(src));
                    else
                        guest.write16(dst, guest.read16(src));
                } else if (stos) {
                    if (width == 1)
                        guest.write8(dst, std::uint8_t(ax));
                    else
                        guest.write16(dst, ax);
                } else if (lods) {
                    if (width == 1)
                        guest.reg(UC_X86_REG_AL, guest.read8(src));
                    else
                        guest.reg(UC_X86_REG_AX, guest.read16(src));
                } else {
                    const auto left = op.opcode >= 0xae
                                          ? (width == 1 ? ax & 0xff : ax)
                                          : (width == 1 ? guest.read8(src) : guest.read16(src));
                    const auto right = width == 1 ? guest.read8(dst) : guest.read16(dst);
                    zero = left == right;
                }
                if (!stos && op.opcode < 0xae)
                    si = std::uint16_t(int(si) + direction);
                if (!lods)
                    di = std::uint16_t(int(di) + direction);
                if (repeat_done())
                    break;
            }
            if (op.rep)
                guest.reg(UC_X86_REG_CX, std::uint16_t(count));
            guest.reg(UC_X86_REG_SI, si);
            guest.reg(UC_X86_REG_DI, di);
            if (compares) {
                auto flags = guest.eflags();
                flags = zero ? flags | 0x40u : flags & ~0x40u;
                guest.eflags(flags);
            }
            guest.reg(UC_X86_REG_IP, std::uint16_t(ip + length));
        } else {
            guest.ignore_writes = true;
            if (memory != raw)
                uc_mem_write(cpu, start, raw.data(), raw.size());
            guest.ignore_writes = false;
            guest.writes.clear();
            uc_ctl_flush_tb(cpu);
            const auto status = uc_emu_start(cpu, start, 0xffffffff, 0, 1);
            if (status != UC_ERR_OK)
                throw std::runtime_error(std::string("prefetch stub stopped: ") +
                                         uc_strerror(status) + hex_bytes(raw));
            if (memory != raw) {
                std::vector<bool> touched(length);
                for (const auto [address, size] : guest.writes)
                    for (int n = 0; n < size; ++n) {
                        const auto where = (address + std::uint32_t(n)) & 0xfffff;
                        if (where >= start && where < start + length)
                            touched[where - start] = true;
                    }
                guest.ignore_writes = true;
                for (std::size_t n = 0; n < length; ++n)
                    if (!touched[n])
                        guest.write8(start + std::uint32_t(n), memory[n]);
                guest.ignore_writes = false;
            }
        }

        const auto entry0 = guest.read8(base);
        const auto entry1 = guest.read8(base + 1);
        const auto entry2 = guest.read8(base + 2);
        const bool entry = entry0 == 0xe9 && entry1 == 0x4d && entry2 == 0x1b;
        // The jmp at the COM entry, or the first instruction it lands on.
        if (entry && cs == psp && (ip == 0x100 || ip == 0x1c50)) {
            std::vector<std::uint8_t> plain(image.size());
            uc_mem_read(cpu, base, plain.data(), plain.size());
            return plain;
        }
    }
    throw std::runtime_error("prefetch stub did not reach its decrypted entry");
}

} // namespace jf2
