// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "drive.hpp"
#include "keyboard.hpp"
#include "opl.hpp"
#include "pit.hpp"
#include "simulator.hpp"
#include "vga.hpp"
#include <array>
#include <cstdint>
#include <ctime>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <unicorn/unicorn.h>
#include <vector>

namespace jf2 {

// Always plugged in: the game treats a missing joystick as full deflection,
// while a centered one leaves the keyboard in control.
struct Joystick {
    double x = 0, y = 0; // -1..1
    bool buttons[2]{};
    // Reads of port 201h while an axis is in the middle, and how many more or
    // fewer at its limits: the range that JetFighter II assumes before calibration.
    static constexpr unsigned center = 300, reach = 150;
};

// What the player is looking at, as far as input is concerned.
enum class Screen {
    main_menu, // JF2A.EXE, which uses the mouse
    panel,     // the simulator's menus, briefing and pause
    flight,
};

struct MouseState {
    int x = 320, y = 100; // INT 33h virtual coordinates
    int min_x = 0, max_x = 639, min_y = 0, max_y = 199;
    int motion_x = 0, motion_y = 0;
    int visibility = -1;
    unsigned buttons = 0;
    struct {
        unsigned presses = 0, press_x = 0, press_y = 0, releases = 0, release_x = 0, release_y = 0;
    } history[3];
};

// A real-mode PC. Unicorn runs the guest instructions. Everything the guest
// expects from DOS, the BIOS and the hardware is implemented by the host.
//
// Every interrupt vector starts out pointing at a small stub in segment
// F000h that executes the same INT again. An INT raised by its own stub is a
// request for the host service; any other INT is delivered through the
// guest's vector table. Guest code can therefore hook, chain and far-call
// vectors exactly as it would on a PC.
class Machine {
  public:
    struct Config {
        unsigned cycles_per_ms = 12000; // approximate instructions per ms
        bool trace = false;
        std::time_t start_time = 0; // local clock presented to the guest
    };
    Machine(Drive &drive, Config config);
    ~Machine();
    Machine(const Machine &) = delete;
    Machine &operator=(const Machine &) = delete;

    // Loads the first program. tail is the command line after its name.
    void start(std::string_view program, std::string_view tail);
    // Runs until the clock reaches target or the last program exits.
    void run_until(std::uint64_t target_us);
    // The next time a program starts this one, it returns at once with a code.
    void skip_program(std::string name, std::uint8_t code) { skip_ = {std::move(name), code}; }
    bool exited() const { return exited_; }
    unsigned exit_code() const { return exit_code_; }
    const std::string &program() const { return program_; }

    std::uint64_t now_us() const { return clock_ * 1000000 / Pit::frequency; }
    void key(std::uint16_t code, bool down);
    void move_mouse(double x, double y); // 0..1 across the screen
    void nudge_mouse(double dx, double dy);
    void mouse_button(unsigned index, bool down);
    Screen screen() const;
    Joystick joystick;

    std::vector<std::uint32_t> pixels();
    int width() const { return vga_.width(); }
    int height() const { return vga_.height(); }
    unsigned video_mode() const { return vga_.mode(); }
    // For each of the pixels, see SceneCapture.
    std::vector<Vga::Layer> layers() const { return vga_.layers(); }
    std::vector<std::int16_t> take_audio(); // 48 kHz interleaved stereo

    std::vector<std::uint8_t> read(std::uint32_t address, std::size_t size) const;
    std::string describe_cpu() const;

    // For looking into the simulator while it runs. The address of its data
    // segment is 0 while it does not.
    std::uint32_t simulator_data() const { return simulator_data_; }
    Game game() const { return game_; } // which simulator it is
    // Calls back just before the instruction at a linear address runs. Not
    // to be used from within a callback.
    void watch(std::uint32_t address, std::function<void()> callback);
    void clear_watches();
    void poke16(std::uint32_t address, std::uint16_t value);
    std::uint16_t cpu_register(int unicorn_id) const { return reg(unicorn_id); }
    Vga &vga() { return vga_; }

  private:
    // cpu and hardware, machine.cpp
    std::uint16_t reg(int id) const;
    void reg(int id, std::uint16_t value);
    std::uint8_t reg8(int id) const;
    void reg8(int id, std::uint8_t value);
    std::uint8_t peek8(std::uint32_t address) const;
    std::uint16_t peek16(std::uint32_t address) const;
    void poke8(std::uint32_t address, std::uint8_t value);
    void write(std::uint32_t address, std::span<const std::uint8_t> data);
    std::string read_string(std::uint32_t address, char terminator = 0) const;
    static std::uint32_t linear(std::uint16_t segment, std::uint16_t offset) {
        return std::uint32_t(segment) * 16 + offset;
    }
    void check(uc_err error) const;
    void push(std::uint16_t value);
    void deliver(unsigned vector);
    void sync();
    std::uint32_t port_in(std::uint32_t port, int size);
    void port_out(std::uint32_t port, int size, std::uint32_t value);
    std::uint8_t port_in8(std::uint16_t port);
    void port_out8(std::uint16_t port, std::uint8_t value);
    void on_interrupt(unsigned number);
    void on_block(std::uint64_t address, std::uint32_t size);
    bool on_invalid();
    bool block_interrupt_shadow() const;
    void poll_interrupts();
    void log_once(const std::string &message);
    void fail(const std::string &message);
    template <class F> void guarded(F &&function);
    void install_rom();
    void prepare_simulator();
    void prepare_first_simulator();

    // Flags seen by the caller of a host service live in its INT frame.
    void frame_flag(std::uint16_t flag, bool value);
    void wait_and_retry();
    void host_service(unsigned number);

    // bios.cpp
    void int10();
    void int10_palette();
    void int10_font();
    void int15();
    void int16();
    void int1a();
    void int33();
    void bios_timer();
    void bios_keyboard();
    void set_video_mode(std::uint8_t mode);
    void teletype(std::uint8_t character, std::uint8_t color);
    void put_character(std::uint8_t character, std::optional<std::uint8_t> attribute,
                       unsigned column, unsigned row, unsigned page);
    void scroll(bool down);
    void set_cursor(unsigned column, unsigned row, unsigned page);

    // dos.cpp
    struct Handle {
        int fd = -1;
        bool device = false, open = false;
        std::uint16_t owner = 0;
        unsigned access = 0;
        std::string name;
    };
    struct Saved {
        std::array<std::uint16_t, 14> regs{};
        std::string program;
        std::uint16_t psp = 0;       // the parent's current PSP
        std::uint16_t child_psp = 0; // as created by EXEC
    };
    void int21();
    void dos_call(unsigned function);
    void reset_arena();
    std::uint16_t allocate(std::uint16_t paragraphs, std::uint16_t owner, std::uint16_t &largest);
    void release(std::uint16_t segment);
    bool resize(std::uint16_t segment, std::uint16_t paragraphs, std::uint16_t &largest);
    void merge_free(std::uint16_t mcb);
    void check_mcb(std::uint16_t mcb) const;
    void execute(std::string_view program, std::string_view tail, std::uint16_t environment);
    void load_overlay(std::string_view program, std::uint16_t segment, std::uint16_t relocation);
    void make_psp(std::uint16_t segment, std::uint16_t top, std::uint16_t environment,
                  std::string_view tail);
    void terminate(std::uint8_t code, unsigned reason, std::uint16_t keep = 0);
    unsigned new_handle(int fd, std::string name, unsigned access);
    Handle &handle(unsigned number);
    void close_handle(Handle &entry);
    std::vector<std::uint8_t> read_handle(Handle &entry, unsigned count);
    void console(std::uint8_t character);
    void find_next();
    std::uint16_t bios_key_pending() const;
    std::uint16_t take_bios_key();
    std::tm guest_time() const;

    struct Watch {
        Machine *machine;
        std::function<void()> callback;
        uc_hook hook;
    };
    std::vector<std::unique_ptr<Watch>> watches_;
    uc_engine *uc_ = nullptr;
    Drive &drive_;
    Config config_;
    Vga vga_;
    Pit pit_;
    Opl opl_;
    MouseState mouse_;

    std::uint64_t clock_ = 0;          // PIT ticks, synchronized
    std::uint64_t cycles_ = 0;         // executed since the last sync
    std::uint64_t cycle_fraction_ = 0; // cycles * frequency not yet a tick
    std::uint64_t budget_ = 0;
    bool stop_requested_ = false, idle_ = false;
    std::uint32_t last_block_ = 0, last_size_ = 0;
    std::string failure_;
    std::set<std::string> logged_;

    std::array<std::uint32_t, 8> test_registers_{};
    std::uint8_t pic_mask_ = 0, pic_service_ = 0;
    std::deque<std::uint8_t> scancodes_;
    std::uint8_t keyboard_data_ = 0;
    bool keyboard_full_ = false;
    std::uint64_t keyboard_next_ = 0;
    unsigned joystick_reads_ = 1000;   // since the axes were triggered
    std::uint32_t simulator_data_ = 0; // address of its data segment, while it runs
    Game game_ = Game::jetfighter2;
    double nudge_x_ = 0, nudge_y_ = 0; // less than a pixel so far
    bool extended_ = false;
    std::vector<std::int16_t> speaker_;

    std::vector<Handle> handles_;
    std::vector<Saved> parents_;
    std::string program_;
    std::uint16_t psp_ = 0, dta_segment_ = 0, dta_offset_ = 0;
    std::uint16_t return_code_ = 0;
    std::pair<std::string, std::uint8_t> skip_; // see skip_program
    std::uint8_t pending_scan_ = 0;
    bool line_active_ = false; // AH=0Ah is waiting for more keys
    std::uint8_t allocation_strategy_ = 0;
    std::vector<DirEntry> search_;
    bool exited_ = false;
    unsigned exit_code_ = 0;
};

inline constexpr std::uint16_t flag_carry = 1, flag_zero = 0x40, flag_trap = 0x100,
                               flag_interrupt = 0x200;

} // namespace jf2
