/* SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com> */
/* SPDX-License-Identifier: GPL-3.0-or-later */

/* cpu_test MODE [ROUNDS] [SEED] [LENGTH]: runs random instructions, or sequences of
   LENGTH, and prints the state after each. cpu.sh compiles this for Unicorn and for the
   interpreter and compares the two, and jit.sh does it for the interpreter and the
   translator. The modes are flat (32-bit), real, and segments, which is
   16-bit protected mode. */

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef WITH_UNICORN
#include <unicorn/unicorn.h>
#else
#include "cpu.h"
/* Writes the same again, but so that the CPU knows. */
#define uc_ctl_remove_cache(uc, begin, end) uc_mem_write(uc, begin, memory + (begin), (end) - (begin))
#endif
#ifdef JF2_JIT
#include <sys/mman.h>
#endif

enum {
    SIZE = 0x200000,
    /* 32-bit code, whose registers point into the data. */
    CODE = 0x100000,
    DATA = 0x120000,
    STACK = 0x140000,
    /* Segments of 64K for 16-bit code, which may use all of them. */
    CODE_16 = 0x10000,
    DATA_16 = 0x20000,
    STACK_16 = 0x30000,
    GDT = 0x1000,
    C = 1, P = 4, A = 0x10, Z = 0x40, S = 0x80, O = 0x800, D = 0x400,
    NO_MEMORY = 0x10000, /* The addresses in the state of the FPU are not kept. */
};

typedef struct {
    const char *bytes; /* Hexadecimal, with "m" for a ModRM byte and what
                          follows, "0" to "7" after it for a fixed register
                          field, "b" for a random byte and "r" for a
                          register added to the byte before. */
    unsigned undefined; /* Flags that are not compared. */
} Form;

/* For 32-bit code. In 16-bit code the prefix 66 has the opposite meaning, and
   immediate values are adapted to it. */
static const Form forms[] = {
    { "00m", 0 }, { "01m", 0 }, { "02m", 0 }, { "03m", 0 }, { "04b", 0 }, { "05bbbb", 0 },
    { "08m", A }, { "09m", A }, { "0Am", A }, { "0Bm", A }, { "0Cb", A }, { "0Dbbbb", A },
    { "10m", 0 }, { "11m", 0 }, { "12m", 0 }, { "13m", 0 }, { "14b", 0 }, { "15bbbb", 0 },
    { "18m", 0 }, { "19m", 0 }, { "1Am", 0 }, { "1Bm", 0 }, { "1Cb", 0 }, { "1Dbbbb", 0 },
    { "20m", A }, { "21m", A }, { "22m", A }, { "23m", A }, { "24b", A }, { "25bbbb", A },
    { "28m", 0 }, { "29m", 0 }, { "2Am", 0 }, { "2Bm", 0 }, { "2Cb", 0 }, { "2Dbbbb", 0 },
    { "30m", A }, { "31m", A }, { "32m", A }, { "33m", A }, { "34b", A }, { "35bbbb", A },
    { "38m", 0 }, { "39m", 0 }, { "3Am", 0 }, { "3Bm", 0 }, { "3Cb", 0 }, { "3Dbbbb", 0 },
    { "27", O }, { "2F", O }, { "37", O | S | Z | P }, { "3F", O | S | Z | P },
    { "D40A", O | A | C }, { "D50A", O | A | C },
    { "40r", 0 }, { "48r", 0 }, { "50r", 0 }, { "58r", 0 }, { "6640r", 0 }, { "6648r", 0 },
    { "6650r", 0 }, { "6658r", 0 }, { "60", 0 }, { "61", 0 }, { "68bbbb", 0 }, { "6Ab", 0 },
    { "6601m", 0 }, { "6603m", 0 }, { "6605bb", 0 }, { "6611m", 0 }, { "6619m", 0 }, { "6621m", A },
    { "6629m", 0 }, { "662Bm", 0 }, { "6631m", A }, { "6639m", 0 }, { "663Bm", 0 }, { "6609m", A },
    { "69mbbbb", S | Z | A | P }, { "6Bmb", S | Z | A | P }, { "0FAFm", S | Z | A | P },
    { "6669mbb", S | Z | A | P }, { "666Bmb", S | Z | A | P }, { "660FAFm", S | Z | A | P },
    { "80m0b", 0 }, { "80m1b", A }, { "80m2b", 0 }, { "80m3b", 0 }, { "80m4b", A }, { "80m5b", 0 },
    { "80m6b", A }, { "80m7b", 0 }, { "81m0bbbb", 0 }, { "81m2bbbb", 0 }, { "81m3bbbb", 0 },
    { "81m5bbbb", 0 }, { "81m7bbbb", 0 }, { "83m0b", 0 }, { "83m3b", 0 }, { "83m4b", A },
    { "83m5b", 0 }, { "83m7b", 0 }, { "6681m0bb", 0 }, { "6683m7b", 0 }, { "6683m2b", 0 },
    { "84m", A }, { "85m", A }, { "6685m", A }, { "86m", 0 }, { "87m", 0 }, { "6687m", 0 },
    { "88m", 0 }, { "89m", 0 }, { "8Am", 0 }, { "8Bm", 0 }, { "6689m", 0 }, { "668Bm", 0 },
    { "8Dn", 0 }, { "668Dn", 0 }, { "8FC0r", 0 }, { "8Cm3", 0 }, { "90r", 0 }, { "6690r", 0 },
    { "98", 0 }, { "99", 0 }, { "6698", 0 }, { "6699", 0 }, { "9C", 0 }, { "9E", 0 }, { "9F", 0 },
    { "A8b", A }, { "A9bbbb", A }, { "66A9bb", A }, { "B0rb", 0 }, { "B8rbbbb", 0 }, { "66B8rbb", 0 },
    { "A4", 0 }, { "A5", 0 }, { "66A5", 0 }, { "A6", 0 }, { "A7", 0 }, { "AA", 0 }, { "AB", 0 },
    { "AC", 0 }, { "AD", 0 }, { "66AD", 0 }, { "AE", 0 }, { "AF", 0 },
    { "B907000000F3A4", 0 }, { "B905000000F3A5", 0 }, { "B909000000F2AE", 0 }, { "B909000000F3A6", 0 }, { "B903000000F3AB", 0 },
    { "B906000000F3AA", 0 }, { "FDB903000000F3A5", 0 }, { "FDAC", 0 }, { "B90400000066F3AB", 0 },
    { "C0m0b", O }, { "C0m1b", O }, { "C0m4b", O | A | C }, { "C0m5b", O | A | C }, { "C0m7b", O | A },
    { "C1m0b", O }, { "C1m1b", O }, { "C1m2b", O }, { "C1m3b", O }, { "C1m4b", O | A }, { "C1m5b", O | A },
    { "C1m7b", O | A }, { "D0m0", 0 }, { "D0m1", 0 }, { "D0m2", 0 }, { "D0m3", 0 }, { "D0m4", A },
    { "D0m5", A }, { "D0m7", A }, { "D1m0", 0 }, { "D1m1", 0 }, { "D1m2", 0 }, { "D1m3", 0 }, { "D1m4", A },
    { "D1m5", A }, { "D1m7", A }, { "66D1m0", 0 }, { "66D1m1", 0 }, { "66D1m2", 0 }, { "66D1m3", 0 },
    { "66D1m4", A }, { "66D1m5", A }, { "66D1m7", A }, { "D3m0", O }, { "D3m1", O }, { "D3m2", O },
    { "D3m3", O }, { "D3m4", O | A }, { "D3m5", O | A }, { "D3m7", O | A }, { "66C1m203", O },
    { "66C1m30B", O }, { "66C1m405", O | A }, { "66C1m705", O | A }, { "D2m2", O }, { "C0m206", O },
    { "C0m303", O }, { "C6m0b", 0 }, { "C7m0bbbb", 0 }, { "66C7m0bb", 0 }, { "C80400" "00", 0 }, { "D6", 0 },
    { "F6m0b", A }, { "F6m2", 0 }, { "F6m3", 0 }, { "F6m4", S | Z | A | P }, { "F6m5", S | Z | A | P },
    { "F7m0bbbb", A }, { "F7m2", 0 }, { "F7m3", 0 }, { "F7m4", S | Z | A | P }, { "F7m5", S | Z | A | P },
    { "66F7m3", 0 }, { "66F7m4", S | Z | A | P }, { "66F7m5", S | Z | A | P },
    { "31D2F7m6", 0xfff }, { "99F7m7", 0xfff }, { "6699" "66F7m7", 0xfff }, { "30E4F6m6", 0xfff },
    { "F5", 0 }, { "F8", 0 }, { "F9", 0 }, { "FEm0", 0 }, { "FEm1", 0 }, { "FFm0", 0 }, { "FFm1", 0 },
    { "66FFm0", 0 }, { "66FFm1", 0 }, { "FFm6", 0 },
    { "0FA4mb", O | A }, { "0FACmb", O | A }, { "0FA5m", O | A }, { "0FADm", O | A }, { "660FA4m03", O | A },
    { "660FACm07", O | A }, { "0FA3m", O | S | A | P }, { "0FBAm4b", O | S | A | P },
    { "0FBAm5b", O | S | A | P }, { "0FBAm6b", O | S | A | P }, { "0FBAm7b", O | S | A | P },
    { "0FB6m", 0 }, { "0FB7m", 0 }, { "0FBEm", 0 }, { "0FBFm", 0 }, { "660FB6m", 0 }, { "660FBEm", 0 },
    { "0FC0m", 0 }, { "0FC1m", 0 }, { "0FC8r", 0 }, { "0FB0m", 0 }, { "0FB1m", 0 },
    { "0D010000000FBCC0", O | S | A | P | C }, { "0D010000000FBDC8", O | S | A | P | C },
    { "0F90m0", 0 }, { "0F91m0", 0 }, { "0F92m0", 0 }, { "0F93m0", 0 }, { "0F94m0", 0 }, { "0F95m0", 0 },
    { "0F96m0", 0 }, { "0F97m0", 0 }, { "0F98m0", 0 }, { "0F99m0", 0 }, { "0F9Am0", 0 }, { "0F9Bm0", 0 },
    { "0F9Cm0", 0 }, { "0F9Dm0", 0 }, { "0F9Em0", 0 }, { "0F9Fm0", 0 }, { "D5b", O | A | C },
    { "7004", 0 }, { "7204", 0 }, { "7504", 0 }, { "7604", 0 }, { "7804", 0 }, { "7A04", 0 },
    { "7C04", 0 }, { "7E04", 0 }, { "0F8F04000000", 0 }, { "E204", 0 }, { "E004", 0 }, { "E304", 0 },
    { "EB04", 0 }, { "E804000000", 0 }, { "E904000000", 0 }, { "E800000000C3", 0 },
    { "0E" "6887001000" "CB", 0 }, { "1E07", 0 }, 
    { "66B8180064" "8EE0648B03", 0 }, { "0F02C8", 0 },
    /* FPU: values from memory that are small integers and floats. */
    { "DB03DB4304DEC1DB5B08", C | P | A | Z | S | O }, { "DB03DB4304DEE9DB5B08", 0 },
    { "DB03DB4304DEE1DB5B08", 0 }, { "DB03DB4304DEC9DD5B08", 0 }, { "DB03DB4304DEF9DD5B08", 0 },
    { "DB03DB4304DEF1D95B08", 0 }, { "DB03DC4310DD5B08", 0 }, { "DB03D9FADD5B08", 0 },
    { "DB03DB4304D9C9D95B08DB5B0C", 0 }, { "DB03DB4304DED9DFE09E", 0 }, { "DB03DB4304DAE9DFE0", 0 },
    { "DB03D9E0D9E1DB5B08", 0 }, { "DF2BDF7B08", 0 }, { "DF2BDB7B10", 0 }, { "DF03DE4B02DF5B08", 0 },
    { "DB03DA7304DB5308DB5B0C", 0 }, { "DB03DA6304DA6B04DD5B08", 0 }, { "D9E8D9EBDEC9DD5B08", 0 },
    { "DB03DB4304D8D1DFE0DDD8DDD8", 0 }, { "DB03DB4304DCC1DCE9DD5B08DD5B10", 0 },
    { "DB03DB4304DCE1DCF9DD5B08DD5B10", 0 }, { "D9EE" "D9E4DFE0DDD8", 0 }, { "D97B10D96B10", 0 },
    { "DB03DB4304DFF1DDD8", O | S | A }, { "DB03D9E5DFE0DDD8", 0 }, { "DB03DD5B08DD4308DB5B0C", 0 },
    { "DB03DB4304D9F8DB5B08DDD8", 0 }, { "DB03DF7308", 0 },
};

/* Only for 16-bit code. The code begins at offset 80h, its segment is 8 in protected
   mode and 1000h in real mode, which "s" stands for; "d" is the one of the data. */
static const Form forms_16[] = {
    { "B90700F3A4", 0 }, { "B90500F3A5", 0 }, { "B90900F2AE", 0 }, { "B90900F3A6", 0 },
    { "B90300F3AB", 0 }, { "B90600F3AA", 0 }, { "FDB90300F3A5", 0 }, { "B9040066F3AB", 0 },
    { "BEFEFFB90300F3A5", 0 }, { "BFFEFFB90300F3AB", 0 }, { "B90300F3AC", 0 }, { "B90000F3A4", 0 },
    { "7004", 0 }, { "7204", 0 }, { "7504", 0 }, { "7704", 0 }, { "7804", 0 }, { "7D04", 0 },
    { "0F8F0400", 0 }, { "0F840400", 0 }, { "E204", 0 }, { "E004", 0 }, { "E104", 0 }, { "E304", 0 },
    { "EB04", 0 }, { "E80400", 0 }, { "E90400", 0 }, { "E80000C3", 0 }, { "E80000C20600", 0 },
    { "E80000660FB7C0", 0 }, { "FFm6", 0 }, { "66FFm6", 0 }, { "8Fm0", 0 }, { "668Fm0", 0 },
    { "60", 0 }, { "61", 0 }, { "6660", 0 }, { "6661", 0 }, { "C8040000", 0 }, { "C8100001", 0 },
    { "C8100003", 0 }, { "66C8100000", 0 }, { "66C8100003", 0 }, { "C9", 0 }, { "66C9", 0 },
    { "9C", 0 }, { "669C", 0 }, { "50669D", 0 }, { "68D50E9D", 0 }, { "68D7029D9C", 0 },
    { "06", 0 }, { "0E", 0 }, { "16", 0 }, { "1E", 0 }, { "0FA0", 0 }, { "660E", 0 },
    { "1E07", 0 }, { "161F", 0 }, { "160FA1", 0 }, { "1E17", 0 }, { "8Cm3", 0 }, { "8Cm1", 0 },
    { "8CD88EC0", 0 }, { "8CD08EE8", 0 }, { "8CD88ED0", 0 },
    { "D7", 0 }, { "2ED7", 0 }, { "268Bm", 0 }, { "368Am", 0 }, { "3E8Bm", 0 }, { "2E8Bm", 0 },
    { "8Dn", 0 }, { "668Dn", 0 }, { "A0bb", 0 }, { "A1bb", 0 }, { "66A1bb", 0 }, { "A2bb", 0 },
    { "A3bb", 0 }, { "26A3bb", 0 },
    { "9A9000s", 0 }, { "EA9000s", 0 }, { "0E688800CB", 0 }, { "0E688900CA0800", 0 },
    { "9C0E688700CF", 0 }, { "660EB80000506689E066669C", 0 }, { "0E17", 0 },
    { "C706FE00dC5F6", 0 }, { "C41EFC00", 0 }, { "C706000100" "00C7060201dC41E0001", 0 },
    { "C7060001" "3412C7060201dC5360001", 0 }, { "C70600013412C7060201dC4360001", 0 },
    { "C70600013412C7060201d0FB4360001", 0 }, { "C70600013412C7060201d0FB2260001", 0 },
    { "C706000190" "00C7060201sFF2E0001", 0 }, { "C706000190" "00C7060201sFF1E0001", 0 },
    { "C70600019000FF260001", 0 }, { "C70600019000FF160001", 0 },
    { "B80000E89000", 0 }, { "0F02C3", 0 }, { "B8d0F00E0", 0 }, { "B8d0F02D8", 0 },
    { "B8d0F03D8", 0 }, { "B8s0F00E8", 0 }, { "B8s0F02D8", 0 }, { "63C3", 0 },
    { "31C98EC1", 0 }, { "31C98ED1", 0 }, { "B9F8008EC1", 0 }, { "D50A", O | A | C },
    { "31DBF7F3", 0xfff }, { "CD21", 0 }, { "CE", 0 }, { "0F0B", 0 }, { "0FFF", 0 },
    { "DB06" "0001D9E8DEC1DB1E0801", 0 }, { "D9E8D936" "0001D926" "0001DFE0DDD8", NO_MEMORY },
    { "D9E8DD36" "0001DD260001DFE0DDD8", NO_MEMORY },
};

static uint32_t seed = 1;
static bool code_16; /* Assemble for it. */
static uint16_t code_segment, data_segment;

static uint32_t next(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static uint8_t *memory;
static uint8_t code[1024];
static int length;

static int digit(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* Memory operands stay near the registers, which point into the data. */
static void add_modrm(int fixed, bool memory_only)
{
    if (code_16) {
        uint8_t modrm = (uint8_t)next();
        if (fixed >= 0)
            modrm = (uint8_t)((modrm & 0xc7) | fixed << 3);
        if (memory_only)
            modrm &= 0x7f;
        code[length++] = modrm;
        int size = modrm >> 6 == 1 ? 1 : modrm >> 6 == 2 || (modrm & 0xc7) == 6 ? 2 : 0;
        while (size--)
            code[length++] = (uint8_t)next();
        return;
    }
    uint8_t modrm = (uint8_t)next();
    if (fixed >= 0)
        modrm = (uint8_t)((modrm & 0xc7) | fixed << 3);
    if (memory_only)
        modrm &= 0x7f;
    int mod = modrm >> 6, rm = modrm & 7;
    code[length++] = modrm;
    if (mod == 3)
        return;
    int displacement = mod == 1 ? 1 : mod == 2 ? 4 : 0;
    if (rm == 4) {
        uint8_t sib = (uint8_t)next();
        sib |= 4 << 3; /* No index, or EBP. */
        if (next() & 1)
            sib = (uint8_t)((sib & 7) | 0x28 | 0x00);
        if ((sib & 7) == 5 && !mod)
            displacement = 4;
        /* Two pointers would leave the memory, but EBP may be the index of
           an absolute address. */
        if ((sib >> 3 & 7) == 5 && !((sib & 7) == 5 && !mod))
            sib |= 0x20 | 4 << 3;
        if ((sib >> 3 & 7) == 5)
            sib &= 0x3f;
        code[length++] = sib;
        if (displacement == 4 && !mod) {
            uint32_t value = (sib >> 3 & 7) == 5 ? next() & 0xff : DATA + (next() & 0xff);
            memcpy(code + length, &value, 4);
            length += 4;
            return;
        }
    } else if (rm == 5 && !mod) {
        uint32_t value = DATA + (next() & 0xff);
        memcpy(code + length, &value, 4);
        length += 4;
        return;
    }
    uint32_t value = (uint32_t)(int32_t)(int8_t)next();
    memcpy(code + length, &value, (size_t)displacement);
    length += displacement;
}

static void assemble(const char *form)
{
    while (*form) {
        if (*form == 'm' || *form == 'n') {
            bool memory_only = *form++ == 'n';
            int fixed = -1;
            /* A single digit is the register field, if no byte starts here. */
            int digits = 0;
            while (digit(form[digits]) >= 0)
                ++digits;
            if (digits & 1)
                fixed = digit(*form++);
            add_modrm(fixed, memory_only);
        } else if (*form == 'b') {
            code[length++] = (uint8_t)next();
            ++form;
        } else if (*form == 's' || *form == 'd') {
            const uint16_t segment = *form++ == 's' ? code_segment : data_segment;
            code[length++] = (uint8_t)segment;
            code[length++] = (uint8_t)(segment >> 8);
        } else if (*form == 'r') {
            code[length - 1] |= next() & 7;
            ++form;
        } else {
            code[length++] = (uint8_t)(digit(form[0]) << 4 | digit(form[1]));
            form += 2;
        }
    }
}

/* A form of 32-bit code for 16-bit code, or false if there is none. */
static bool adapt(const char *form, char *to)
{
    /* Several instructions, absolute addresses and jumps. */
    static const char *const without[] = { "31D2", "99F7", "6699", "30E4", "0D01", "0E68", "66B8180064",
                                           "9A", "68", "D9", "DB", "DC", "DD", "DE", "DF", "C8", "E", "7", "0FC8" };
    if (strstr(form, "0000"))
        return false;
    for (size_t i = 0; i < sizeof without / sizeof *without; ++i)
        if (!strncmp(form, without[i], strlen(without[i])))
            return false;
    const bool was_16 = !strncmp(form, "66", 2);
    strcpy(to, form);
    const size_t size = strlen(to);
    if (size > 4 && !strcmp(to + size - 4, "bbbb"))
        to[size - 2] = 0;
    else if (was_16 && size > 4 && !strcmp(to + size - 2, "bb"))
        strcpy(to + size, "bb");
    return true;
}

/* Adds more instructions. Returns the flags that are undefined after them. */
static unsigned add_sequence(int count)
{
    const size_t form_count = sizeof forms / sizeof *forms, all = form_count + sizeof forms_16 / sizeof *forms_16;
    unsigned undefined = 0;
    while (count > 0) {
        const size_t f = next() % (code_16 ? all : form_count);
        const Form *form = f < form_count ? &forms[f] : &forms_16[f - form_count];
        char bytes[64];
        strcpy(bytes, form->bytes);
        if (code_16 && f < form_count && !adapt(form->bytes, bytes))
            continue;
        const size_t size = strlen(bytes);
        /* Those that go elsewhere or put the stack over the code. */
        static const char *const others[] = { "C3", "CB", "C20600", "CB", "CF", "CA0800", "0E17", "CD21" };
        bool leaves = strchr(bytes, 's') || strstr(bytes, "FF260001") || strstr(bytes, "FF160001");
        for (size_t i = 0; i < sizeof others / sizeof *others; ++i)
            leaves = leaves || (size >= strlen(others[i]) && !strcmp(bytes + size - strlen(others[i]), others[i]));
        if (leaves || (f < form_count && bytes[0] == 'D' && bytes[1] > '7'))
            continue;
        /* The translator loses AF at jumps, so nothing may use it then. */
        static const char *const users[] = { "27", "2F", "37", "3F", "9C", "669C", "9F", "68D7029D9C", "660EB80000506689E066669C" };
        bool uses = false;
        for (size_t i = 0; i < sizeof users / sizeof *users; ++i)
            uses = uses || !strcmp(bytes, users[i]);
        if (uses && undefined & A)
            continue;
        assemble(bytes);
        undefined |= form->undefined;
        /* These end what is translated together. */
        if (strstr(bytes, "9D") || strstr(bytes, "0F0") || strstr(bytes, "0FFF") || !strcmp(bytes, "CE") || strstr(bytes, "E8") ||
            strstr(bytes, "C41E") || strstr(bytes, "C436") || strstr(bytes, "C536") || strstr(bytes, "0FB4360") ||
            strstr(bytes, "0FB2260") || strstr(bytes, "8ED") || strstr(bytes, "8EC"))
            undefined |= A;
        /* Jumps skip 4 bytes: inc eax, cmc, inc ebx, nop. */
        if (strchr("7E0", bytes[0]) && (strstr(bytes, "04") == bytes + 2 || !strncmp(bytes, "0F8", 3))) {
            assemble("40F54390");
            undefined |= A;
        }
        --count;
    }
    return undefined;
}

static int vector;

static void on_interrupt(uc_engine *uc, uint32_t number, void *user)
{
    (void)user;
    vector = (int)number;
    uc_emu_stop(uc);
}

static bool on_invalid(uc_engine *uc, void *user)
{
    (void)user;
    vector = 6;
    uc_emu_stop(uc);
    return true;
}

static void set_descriptor(int selector, uint32_t base, bool is_code, bool small)
{
    uint8_t entry[8] = { 0xff, 0xff, (uint8_t)base, (uint8_t)(base >> 8), (uint8_t)(base >> 16),
                         is_code ? 0x9b : 0x93, small ? 0 : 0xcf, (uint8_t)(base >> 24) };
    memcpy(memory + GDT + selector, entry, 8);
}

static void fill(uint32_t from, uint32_t size)
{
    for (uint32_t i = 0; i < size; i += 4) {
        const uint32_t value = next();
        memcpy(memory + from + i, &value, 4);
    }
}

static uint64_t sum(uint32_t from, uint32_t size, uint64_t start)
{
    for (uint32_t i = 0; i < size; i += 8) {
        uint64_t value;
        memcpy(&value, memory + from + i, 8);
        start = (start ^ value) * 0x100000001b3;
        start ^= start >> 29;
    }
    return start;
}

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    const bool real = !strcmp(argv[1], "real");
    code_16 = strcmp(argv[1], "flat");
    const int rounds = argc > 2 ? atoi(argv[2]) : 100;
    seed = argc > 3 ? (uint32_t)atoi(argv[3]) : 1;
    const int sequence = argc > 4 ? atoi(argv[4]) : 1;
    code_segment = real ? CODE_16 / 16 : 8;
    data_segment = real ? DATA_16 / 16 : 16;
    const uint16_t stack_segment = real ? STACK_16 / 16 : 24;
    const uint32_t start = (code_16 ? CODE_16 : CODE) + 128;
#ifdef JF2_JIT
    /* As in src/platform.cpp. */
    memory = mmap(NULL, ((size_t)1 << 32) + 65536, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (memory == MAP_FAILED || mprotect(memory, SIZE, PROT_READ | PROT_WRITE))
        return 1;
#else
    if (posix_memalign((void **)&memory, 4096, SIZE))
        return 1;
#endif
    memset(memory, 0, SIZE);
    uc_engine *uc;
    uc_hook hook;
    if (uc_open(UC_ARCH_X86, real ? UC_MODE_16 : UC_MODE_32, &uc) ||
        uc_mem_map_ptr(uc, 0, SIZE, UC_PROT_ALL, memory))
        return 1;
#ifdef JF2_JIT
    uint64_t cycles = 0;
    uc_set_clock(uc, &cycles, NULL, NULL, NULL);
    if (!uc_translate(uc) && !getenv("JETFIGHTER_NO_JIT"))
        return 1;
#endif
    uc_hook_add(uc, &hook, UC_HOOK_INTR, (void *)on_interrupt, NULL, 1, 0);
    uc_hook_add(uc, &hook, UC_HOOK_INSN_INVALID, (void *)on_invalid, NULL, 1, 0);

    static const int registers[] = { UC_X86_REG_EAX, UC_X86_REG_ECX, UC_X86_REG_EDX, UC_X86_REG_EBX,
                                     UC_X86_REG_ESP, UC_X86_REG_EBP, UC_X86_REG_ESI, UC_X86_REG_EDI };
    static const int segments[] = { UC_X86_REG_CS, UC_X86_REG_SS, UC_X86_REG_DS, UC_X86_REG_ES,
                                    UC_X86_REG_FS, UC_X86_REG_GS };
    const size_t form_count = sizeof forms / sizeof *forms,
                 all = form_count + (code_16 ? sizeof forms_16 / sizeof *forms_16 : 0);
    for (int round = 0; round < rounds; ++round) {
        for (size_t f = 0; f < all; ++f) {
            const Form *form = f < form_count ? &forms[f] : &forms_16[f - form_count];
            char bytes[64];
            strcpy(bytes, form->bytes);
            if (code_16 && f < form_count && !adapt(form->bytes, bytes))
                continue;
            if (code_16) {
                fill(DATA_16, 0x10000);
                fill(STACK_16, 0x10000);
            } else {
                fill(DATA - 256, 1024);
                fill(STACK - 512, 1024);
            }
            bool fpu = f < form_count && bytes[0] == 'D' && bytes[1] >= '9' && strlen(bytes) > 4;
            for (int i = 0; fpu && i < 16; i += 4) {
                int32_t value = (int32_t)next() >> (next() % 28);
                memcpy(memory + DATA + i, &value, 4);
            }
            double number = (double)(int32_t)next() / 4096;
            if (fpu)
                memcpy(memory + DATA + 16, &number, 8);
            length = 0;
            unsigned undefined = form->undefined;
            if (sequence > 1) {
                undefined = add_sequence(sequence);
                strcpy(bytes, "sequence");
                if (!code_16) /* These write further away. */
                    memset(memory, 0, SIZE);
            } else {
                assemble(bytes);
            }
            /* The instruction before may have written anywhere. */
            memset(memory, 0, 0x10000);
            set_descriptor(8, code_16 ? CODE_16 : 0, true, code_16);
            set_descriptor(16, code_16 ? DATA_16 : 0, false, code_16);
            set_descriptor(24, code_16 ? STACK_16 : 0x40, false, code_16);
            /* Wherever a jump goes, it ends at once. */
            memset(memory + start - 128, 0xcc, code_16 ? 0x10000 : 1024);
            memcpy(memory + start, code, (size_t)length);
            uc_ctl_remove_cache(uc, start - 128, start + (code_16 ? 0xff80 : 896));
            if (!real) {
                /* CS of 32 bits first, for the size of the stack. */
                uc_x86_mmr gdt = { .base = GDT, .limit = 0xff };
                uc_reg_write(uc, UC_X86_REG_GDTR, &gdt);
            }

            uint32_t values[8];
            for (int i = 0; i < 8; ++i) {
                values[i] = i == 4 ? STACK : next() & 3 || i >= 3 ? DATA + (next() & 63) : next();
                /* Some instructions only see interesting values this way. */
                if ((!fpu && i < 3 && !strchr(bytes, 'm')) || code_16)
                    values[i] = next();
                if (code_16 && i == 4)
                    values[i] = (values[i] & 0xffff0000) | 0x8000;
                if (fpu && i == 3)
                    values[i] = DATA;
                uc_reg_write(uc, registers[i], &values[i]);
            }
            uint32_t flags = 0x202 | (next() & (C | P | A | Z | S | O));
            uint32_t given = flags;
            uc_reg_write(uc, UC_X86_REG_EFLAGS, &flags);
            for (int i = 0; i < 6; ++i) {
                uint16_t selector = !i ? code_segment : i == 1 && code_16 ? stack_segment : data_segment;
                uc_reg_write(uc, segments[i], &selector);
            }
            uint16_t control = 0x27f, status = 0, tags = 0xffff;
            uc_reg_write(uc, UC_X86_REG_FPCW, &control);
            uc_reg_write(uc, UC_X86_REG_FPSW, &status);
            uc_reg_write(uc, UC_X86_REG_FPTAG, &tags);
            vector = -1;
#ifdef JF2_JIT
            cycles = 0;
#endif
            uc_err error = uc_emu_start(uc, code_16 && !real ? 128 : start, 0xffffffff, 0, 0);

            printf("%s %d:", bytes, round);
            for (int i = 0; i < length; ++i)
                printf(" %02x", code[i]);
            printf(" (eax=%x ecx=%x edx=%x fl=%x) ->", values[0], values[1], values[2], given);
            if (error) {
                printf(" error\n");
                continue;
            }
            /* Unicorn forgets that it delivered an exception, so that the next is
               a double fault. */
            if (vector == 3 || vector == 0x21)
                printf(" int %d", vector);
            else
                printf(" exception");
            for (int i = 0; i < 8; ++i) {
                uint32_t value;
                uc_reg_read(uc, registers[i], &value);
                printf(" %x", value);
            }
            for (int i = 0; i < 6; ++i) {
                uint16_t value;
                uc_reg_read(uc, segments[i], &value);
                printf(" %x", value);
            }
            uint32_t eip;
            uc_reg_read(uc, UC_X86_REG_EIP, &eip);
            uc_reg_read(uc, UC_X86_REG_EFLAGS, &flags);
            unsigned mask = C | P | A | Z | S | O | D | 0x7300;
            uint64_t memory_sum = undefined & NO_MEMORY ? 0 : code_16 ? sum(DATA_16, 0x20000, 1)
                                          : sum(DATA - 256, 1024, sum(STACK - 512, 1024, 1));
#ifdef JF2_JIT
            printf(" cycles %llu", (unsigned long long)cycles);
#endif
            printf(" ip %x flags %x memory %llx\n", eip, flags & mask & ~undefined,
                   (unsigned long long)memory_sum);
        }
    }
    uc_close(uc);
    return 0;
}
