// SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
#include "cpu.h"
#include "dpmi.hpp"
#include "drive.hpp"
#include "keyboard.hpp"
#include "opl.hpp"
#include "pit.hpp"
#include "platform.hpp"
#include "simulator.hpp"
#include "soundblaster.hpp"
#include "vga.hpp"
#include <algorithm>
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
#include <vector>

namespace jf2 {

// Always plugged in: the game treats a missing joystick as full deflection,
// while a centered one leaves the keyboard in control.
struct Joystick {
    double x = 0, y = 0; // -1..1
    bool buttons[2]{};
    double rudder = 0; // right is positive; only for JetFighter III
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
    struct Presses {
        unsigned presses = 0, press_x = 0, press_y = 0, releases = 0, release_x = 0, release_y = 0;
        template <class Io> void state(Io &io) {
            io(presses, press_x, press_y, releases, release_x, release_y);
        }
    } history[3];
    // The routine that a program wants called, for which of the events, and
    // what has happened since it was.
    std::uint16_t handler_segment = 0, handler_offset = 0, handler_events = 0;
    std::uint16_t events = 0;
    template <class Io> void state(Io &io) {
        io(x, y, min_x, max_x, min_y, max_y, motion_x, motion_y, visibility, buttons, history,
           handler_segment, handler_offset, handler_events, events);
    }
};

// A real-mode PC. cpu.c runs the guest instructions. Everything the guest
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
        bool sound_blaster = false; // and not just an AdLib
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
    // Between runs: changes Config::cycles_per_ms.
    void speed(unsigned cycles_per_ms) { config_.cycles_per_ms = std::max(cycles_per_ms, 1u); }
    bool exited() const { return exited_; }
    unsigned exit_code() const { return exit_code_; }
    const std::string &program() const { return program_; }

    std::uint64_t now_us() const { return clock_ * 1000000 / Pit::frequency; }
    // The same from within a callback of watch(), where that lags behind.
    std::uint64_t precise_us() const { return now_us() + cycles_ * 1000 / config_.cycles_per_ms; }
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

    // All of the PC, to go on from there later. Between runs. The files that the program
    // has open are opened again, but what is in them is not part of it. Loading ends all
    // watches, and changes nothing if it throws.
    std::vector<std::uint8_t> snapshot();
    void restore(std::vector<std::uint8_t> state);

    std::vector<std::uint8_t> read(std::uint32_t address, std::size_t size) const;
    std::string describe_cpu() const;
    // Everything a program can use: conventional memory, and with a program in
    // protected mode all up to the end of extended memory.
    std::span<const std::uint8_t> memory() const {
        return {memory_, dpmi_ ? std::size_t(Dpmi::memory_end) : 0xa0000};
    }

    // For looking into the simulator while it runs. The address of its data
    // segment is 0 while it does not.
    std::uint32_t simulator_data() const { return simulator_data_; }
    Game game() const { return game_; } // which simulator it is
    std::span<std::uint8_t> writable_memory() {
        return {memory_, dpmi_ ? std::size_t(Dpmi::memory_end) : 0xa0000};
    }
    // Calls back just before the instruction at a linear address runs, in protected
    // mode if it is in extended memory. Not to be used from within a callback.
    void watch(std::uint32_t address, std::function<void()> callback);
    void clear_watches();
    void poke16(std::uint32_t address, std::uint16_t value);
    std::uint16_t cpu_register(int id) const { return reg(id); }
    std::uint32_t wide_register(int id) const { return wide_reg(id); }
    // In a protected-mode instruction watch, resume at another offset in CS.
    void resume_at(std::uint32_t offset) { wide_reg(UC_X86_REG_EIP, offset); }
    Vga &vga() { return vga_; }

  private:
    // savestate.cpp
    void state(StateIo &io);
    void memory_state(StateIo &io, std::uint32_t size);
    void handle_state(StateIo &io);
    void remove_protected_cpu();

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
    void add_hooks(uc_engine *uc, bool of_protected);
    void map_memory(uc_engine *uc, std::uint32_t size);
    // Which CPU runs now.
    bool in_protected() const { return dpmi_ && dpmi_->active; }
    uc_engine *running() const { return in_protected() ? dpmi_->uc : uc_; }
    void push(std::uint16_t value);
    void deliver(unsigned vector);
    void sync();
    std::uint32_t port_in(std::uint32_t port, int size);
    void port_out(std::uint32_t port, int size, std::uint32_t value);
    std::uint8_t port_in8(std::uint16_t port);
    void port_out8(std::uint16_t port, std::uint8_t value);
    void on_interrupt(unsigned number);
    bool on_invalid();
    void poll_interrupts();
    bool interrupts_enabled() const;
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

    // dpmi.cpp
    std::uint32_t wide_reg(int id) const; // of the CPU in protected mode
    void wide_reg(int id, std::uint32_t value);
    void wide_half(int id, std::uint16_t value);
    Dpmi::Registers registers(bool of_protected) const;
    void registers(bool of_protected, const Dpmi::Registers &r);
    Dpmi::Registers simulated_registers(std::uint32_t at) const;
    std::uint32_t wide_peek(std::uint32_t address, unsigned size) const;
    void wide_poke(std::uint32_t address, unsigned size, std::uint32_t value);
    std::uint64_t descriptor(std::uint16_t selector) const;
    void descriptor(std::uint16_t selector, std::uint64_t value);
    std::uint64_t segment_descriptor(std::uint16_t segment) const;
    std::uint32_t segment_base(std::uint16_t selector) const;
    void segment_base(std::uint16_t selector, std::uint32_t base);
    std::uint16_t new_selectors(unsigned count);
    std::uint16_t new_segment(std::uint32_t base, std::uint32_t limit, std::uint8_t rights,
                              bool wide);
    std::uint16_t stack_window(std::uint16_t segment);
    void install_protected_rom();
    void create_protected_cpu();
    void enter_protected();
    void leave_protected();
    void switch_mode(bool to_protected);
    void call_real(Dpmi::Registers r, std::uint16_t segment, std::uint16_t offset, bool with_flags,
                   std::span<const std::uint16_t> arguments = {});
    // The host's stub for each interrupt, in the ROM segment.
    static constexpr std::uint16_t stubs = 0x1000, stub_size = 16;
    static constexpr std::uint16_t mouse_code = 0xa000, mouse_values = 0x40;
    bool serve_directly(const Dpmi::Registers &r, std::uint16_t offset);
    void real_returned();
    void real_callback(unsigned index);
    bool real_trap(unsigned number);
    void reflect(unsigned number, Dpmi::Frame::Kind kind, bool on_stack);
    void on_protected_interrupt(unsigned number);
    void protected_trap(std::uint32_t offset);
    void protected_fault(unsigned number);
    void protected_default(unsigned number, bool on_stack);
    void protected_interrupt(unsigned number);
    void protected_push(std::uint32_t value);
    void protected_flag(std::uint32_t flag, bool value, bool on_stack);
    void protected_returned(bool from_callback);
    bool protected_irq(unsigned vector);
    void use_locked_stack();
    void dpmi_service(std::uint16_t function, bool on_stack);

    // bios.cpp
    void int10();
    void vesa();
    void int2f();
    void int10_palette();
    void int10_font();
    void int15();
    void int16();
    void int1a();
    void int33();
    void aim_motion();
    const std::uint8_t *find_guest_code(std::span<const int> code) const;
    void bios_timer();
    void bios_keyboard();
    void set_video_mode(std::uint8_t mode);
    void describe_video_mode(std::uint8_t number);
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
        std::string name; // as Drive::resolve() has it
        std::string cd;   // the label of the one it is on
    };
    struct Saved {
        std::array<std::uint16_t, 14> regs{};
        std::string program;
        std::uint16_t psp = 0;       // the parent's current PSP
        std::uint16_t child_psp = 0; // as created by EXEC
        template <class Io> void state(Io &io) { io(regs, program, psp, child_psp); }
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
        uc_engine *uc;
        uc_hook hook;
    };
    std::unique_ptr<Watch> add_watch(std::uint32_t address, std::function<void()> callback);
    void change_cds();
    std::unique_ptr<Watch> cd_check_; // stays when the others are cleared
    std::vector<std::unique_ptr<Watch>> watches_;
    uc_engine *uc_ = nullptr; // real mode
    platform::GuestMemory pages_;
    std::uint8_t *const memory_;
    std::unique_ptr<Dpmi> dpmi_; // once a program asked for it
    Drive &drive_;
    Config config_;
    Vga vga_;
    Pit pit_;
    Opl opl_;
    std::optional<SoundBlaster> blaster_;
    std::vector<std::int16_t> digital_; // its output that is not mixed yet
    void deliver_mouse_events();
    MouseState mouse_;
    std::uint64_t mouse_asked_ = 0; // in cycles
    // Where the menus of the third game or of Full Burn keep the cursor, by linear
    // addresses, which are 0 if not found.
    struct GuestCursor {
        std::uint32_t x = 0, y = 0, waiting_x = 0, waiting_y = 0, taken = 0;
        int scale = 1; // motion for a pixel
        template <class Io> void state(Io &io) { io(x, y, waiting_x, waiting_y, taken, scale); }
    };
    std::optional<GuestCursor> guest_cursor_;

    std::uint64_t clock_ = 0;          // PIT ticks, synchronized
    std::uint64_t cycles_ = 0;         // executed since the last sync, counted by the CPU
    std::uint64_t cycle_fraction_ = 0; // cycles * frequency not yet a tick
    std::uint64_t budget_ = 0;
    bool idle_ = false;
    std::string failure_;
    std::set<std::string> logged_;

    std::array<std::uint32_t, 8> test_registers_{};
    std::uint8_t pic_mask_ = 0, pic_service_ = 0;
    bool pic_reads_service_ = false;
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
    bool line_active_ = false;        // AH=0Ah is waiting for more keys
    std::string typed_, typed_ready_; // a line for reads of standard input
    std::uint8_t allocation_strategy_ = 0;
    std::vector<DirEntry> search_;
    bool exited_ = false;
    unsigned exit_code_ = 0;
};

inline constexpr std::uint16_t flag_carry = 1, flag_zero = 0x40, flag_trap = 0x100,
                               flag_interrupt = 0x200;

} // namespace jf2
