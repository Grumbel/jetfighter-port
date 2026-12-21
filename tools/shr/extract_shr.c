/* SPDX-FileCopyrightText: 2026 Ingo Ruhnke <grumbel@gmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Unpack the JetFighter II v1.05wp `_f2.shr` archive.
 * Members are PKWARE DCL streams. Decompression is Mark Adler's blast
 * (tools/shr/blast.c), which keeps its own license.
 */

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blast.h"

struct inbuf {
    unsigned char *p;
    unsigned n;
    int used;
};

static unsigned infun(void *how, unsigned char **buf)
{
    struct inbuf *b = how;

    if (b->used)
        return 0;
    b->used = 1;
    *buf = b->p;
    return b->n;
}

struct outbuf {
    unsigned char *p;
    size_t n;
    size_t cap;
};

static int outfun(void *how, unsigned char *buf, unsigned len)
{
    struct outbuf *o = how;
    size_t cap;
    unsigned char *np;

    if (o->n + len > o->cap) {
        cap = o->cap ? o->cap : 4096;
        while (o->n + len > cap)
            cap *= 2;
        np = realloc(o->p, cap);
        if (!np)
            return 1;
        o->p = np;
        o->cap = cap;
    }
    memcpy(o->p + o->n, buf, len);
    o->n += len;
    return 0;
}

static uint16_t ru16(const unsigned char *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t ru32(const unsigned char *p)
{
    return (uint32_t)p[0]
        | ((uint32_t)p[1] << 8)
        | ((uint32_t)p[2] << 16)
        | ((uint32_t)p[3] << 24);
}

/* 14-byte DOS names from this archive: letters, digits, '_', '.', '-'. */
static int good_name(const char *name)
{
    size_t i;
    unsigned char c;

    if (name[0] < 'A' || name[0] > 'Z')
        return 0;
    for (i = 0; name[i] != '\0'; i++) {
        c = (unsigned char)name[i];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')
            || c == '_' || c == '.' || c == '-')
            continue;
        return 0;
    }
    return i > 0 && i <= 12;
}

int main(int argc, char **argv)
{
    FILE *f;
    FILE *o;
    long sz;
    unsigned char *data;
    uint32_t off;
    int n;
    char name[15];
    char path[4096];
    uint32_t size;
    uint16_t flag;
    unsigned char *comp;
    struct inbuf in;
    struct outbuf out;
    unsigned left;
    unsigned char *inptr;
    int err;

    if (argc != 3) {
        fprintf(stderr, "usage: jf2-extract-shr file.shr outdir\n");
        return 2;
    }

    f = fopen(argv[1], "rb");
    if (!f) {
        fprintf(stderr, "jf2-extract-shr: %s: %s\n", argv[1], strerror(errno));
        return 1;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        fprintf(stderr, "jf2-extract-shr: %s: seek failed\n", argv[1]);
        return 1;
    }
    sz = ftell(f);
    if (sz < 0x38) {
        fprintf(stderr, "jf2-extract-shr: %s: too small\n", argv[1]);
        return 1;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fprintf(stderr, "jf2-extract-shr: %s: seek failed\n", argv[1]);
        return 1;
    }
    data = malloc((size_t)sz);
    if (!data || fread(data, 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "jf2-extract-shr: %s: read failed\n", argv[1]);
        return 1;
    }
    fclose(f);

    off = 0x38;
    n = 0;
    while ((unsigned long)off + 48 <= (unsigned long)sz) {
        memcpy(name, data + off, 14);
        name[14] = '\0';
        if (!good_name(name)) {
            fprintf(stderr, "jf2-extract-shr: bad member name at %#x\n", off);
            return 1;
        }
        flag = ru16(data + off + 14);
        size = ru32(data + off + 20);
        if ((unsigned long)off + 48 + size > (unsigned long)sz) {
            fprintf(stderr, "jf2-extract-shr: truncated member %s\n", name);
            return 1;
        }
        comp = data + off + 48;
        in.p = comp;
        in.n = size;
        in.used = 0;
        out.p = NULL;
        out.n = 0;
        out.cap = 0;
        left = 0;
        inptr = NULL;
        err = blast(infun, &in, outfun, &out, &left, &inptr);
        if (err != 0) {
            fprintf(stderr,
                "jf2-extract-shr: blast %s failed: %d (flag %#x size %u)\n",
                name, err, flag, size);
            free(out.p);
            return 1;
        }
        if ((size_t)snprintf(path, sizeof path, "%s/%s", argv[2], name)
            >= sizeof path) {
            fprintf(stderr, "jf2-extract-shr: path too long for %s\n", name);
            free(out.p);
            return 1;
        }
        o = fopen(path, "wb");
        if (!o) {
            fprintf(stderr, "jf2-extract-shr: %s: %s\n", path, strerror(errno));
            free(out.p);
            return 1;
        }
        if (fwrite(out.p, 1, out.n, o) != out.n) {
            fprintf(stderr, "jf2-extract-shr: write %s failed\n", path);
            fclose(o);
            free(out.p);
            return 1;
        }
        fclose(o);
        free(out.p);
        off += 48 + size;
        n++;
    }

    if ((unsigned long)off != (unsigned long)sz) {
        fprintf(stderr, "jf2-extract-shr: stopped at %#x, file is %#lx\n",
            off, (unsigned long)sz);
        return 1;
    }
    fprintf(stderr, "jf2-extract-shr: %d members\n", n);
    free(data);
    return 0;
}
