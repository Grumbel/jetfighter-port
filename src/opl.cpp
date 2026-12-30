// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "opl.hpp"
#include "opl3.h"
#include "state_io.hpp"
#include <utility>

namespace jf2 {

Opl::Opl(bool third) : chip_(std::make_unique<opl3_chip>()), third_(third) { OPL3_Reset(chip_.get(), sample_rate); }
Opl::~Opl() = default;

bool Opl::expired(unsigned timer, std::uint64_t now_us) const {
    const unsigned period = (256 - value_[timer]) * (timer ? 320 : 80);
    return (control_ & (1 << timer)) && !(control_ & (0x40 >> timer)) &&
           now_us - started_[timer] >= period;
}

std::uint8_t Opl::in(std::uint16_t port, std::uint64_t now_us) {
    if (port & 1)
        return 255;
    const bool a = expired(0, now_us), b = expired(1, now_us);
    return (third_ ? 0 : 6) | (a ? 0x40 : 0) | (b ? 0x20 : 0) | (a || b ? 0x80 : 0);
}

void Opl::out(std::uint16_t port, std::uint8_t value, std::uint64_t now_us) {
    if (!(port & 1)) {
        address_ = value;
        second_ = third_ && (port & 2);
        return;
    }
    if (!second_ && (address_ == 2 || address_ == 3))
        value_[address_ - 2] = value;
    if (!second_ && address_ == 4) {
        if (value & 0x80) { // Reset the flags; the other bits are ignored.
            started_[0] = started_[1] = now_us;
        } else {
            for (unsigned i = 0; i < 2; ++i)
                if ((value & (1 << i)) && !(control_ & (1 << i)))
                    started_[i] = now_us;
            control_ = value;
        }
    }
    render(now_us);
    OPL3_WriteReg(chip_.get(), std::uint16_t(address_ | (second_ ? 0x100 : 0)), value);
}

void Opl::render(std::uint64_t now_us) {
    const std::uint64_t target = now_us * sample_rate / 1000000;
    if (target <= frames_)
        return;
    const auto count = target - frames_, old = std::uint64_t(audio_.size());
    audio_.resize(old + count * 2);
    OPL3_GenerateStream(chip_.get(), audio_.data() + old, std::uint32_t(count));
    frames_ = target;
}

std::vector<std::int16_t> Opl::take_audio(std::uint64_t now_us) {
    render(now_us);
    return std::exchange(audio_, {});
}

// The chip has pointers into itself, which are saved as what they point to.
void Opl::state(StateIo &io) {
    opl3_chip &c = *chip_;
    constexpr std::uint8_t none = 255;
    constexpr int slots = 36;
    const auto link = [&](auto &pointer, auto *first, int number) {
        std::uint8_t index = pointer ? std::uint8_t(pointer - first) : none;
        io(index);
        if (index != none && index >= number)
            throw std::runtime_error("the savestate is damaged");
        pointer = index == none ? nullptr : first + index;
    };
    // An output of a slot, its feedback, or silence.
    const auto signal = [&](std::int16_t *&pointer) {
        std::uint8_t index = pointer ? 2 * slots : none;
        for (int i = 0; i < slots; ++i)
            if (pointer == &c.slot[i].out || pointer == &c.slot[i].fbmod)
                index = std::uint8_t(2 * i + (pointer == &c.slot[i].fbmod));
        io(index);
        pointer = index == none        ? nullptr
                  : index >= 2 * slots ? &c.zeromod
                  : index & 1          ? &c.slot[index / 2].fbmod
                                       : &c.slot[index / 2].out;
    };
    for (opl3_slot &s : c.slot) {
        link(s.channel, c.channel, 18);
        signal(s.mod);
        bool trembles = s.trem == &c.tremolo;
        io(trembles);
        s.trem = trembles ? &c.tremolo : reinterpret_cast<std::uint8_t *>(&c.zeromod);
        io(s.out, s.fbmod, s.prout, s.eg_rout, s.eg_out, s.eg_inc, s.eg_gen, s.eg_rate, s.eg_ksl,
           s.reg_vib, s.reg_type, s.reg_ksr, s.reg_mult, s.reg_ksl, s.reg_tl, s.reg_ar, s.reg_dr,
           s.reg_sl, s.reg_rr, s.reg_wf, s.key, s.pg_reset, s.pg_phase, s.pg_phase_out, s.slot_num);
    }
    for (opl3_channel &h : c.channel) {
        for (opl3_slot *&slot : h.slotz)
            link(slot, c.slot, slots);
        link(h.pair, c.channel, 18);
        for (std::int16_t *&out : h.out)
            signal(out);
        io(h.chtype, h.f_num, h.f_num_reg, h.block, h.block_reg, h.fb, h.con, h.alg, h.ksv, h.cha,
           h.chb, h.chc, h.chd, h.ch_num);
    }
    io(c.timer, c.eg_timer, c.eg_timerrem, c.eg_state, c.eg_add, c.eg_timer_lo, c.newm, c.nts,
       c.rhy, c.vibpos, c.vibshift, c.tremolo, c.tremolopos, c.tremoloshift, c.noise, c.zeromod,
       c.mixbuff, c.rm_hh_bit2, c.rm_hh_bit3, c.rm_hh_bit7, c.rm_hh_bit8, c.rm_tc_bit3,
       c.rm_tc_bit5, c.rateratio, c.samplecnt, c.oldsamples, c.samples, c.writebuf_samplecnt,
       c.writebuf_cur, c.writebuf_last, c.writebuf_lasttime);
    for (opl3_writebuf &w : c.writebuf)
        io(w.time, w.reg, w.data);
    io(audio_, frames_, started_, second_, address_, control_, value_);
}

} // namespace jf2
