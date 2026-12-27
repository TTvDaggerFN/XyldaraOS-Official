/* SPDX-License-Identifier: LicenseRef-YeeYeeOS-Proprietary */
/*
 * yef -- YeeYeeOS Executable Format (YEF) host-side packager, inspector,
 * validator, and extractor. Version 0.1.0 implements YEF 1.0-draft unsigned
 * developer images with SHA-256 content integrity. Signature verification is
 * specified but intentionally reports "not implemented" rather than claiming
 * unverified trust.
 */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define YEF_HEADER_SIZE        160u
#define YEF_SECTION_SIZE       48u
#define YEF_MAX_SECTIONS       64u
#define YEF_MAX_FILE_SIZE      (64u * 1024u * 1024u)
#define YEF_ARCH_X86_64        0x8664u
#define YEF_ABI_VERSION        1u
#define YEF_FORMAT_MAJOR       1u
#define YEF_FORMAT_MINOR       0u
#define YEF_IMAGE_EXECUTABLE   1u
#define YEF_IMAGE_SHARED       2u
#define YEF_FLAG_SIGNED        0x0001u
#define YEF_FLAG_DEV_UNSIGNED  0x0002u
#define YEF_FLAG_RELOCATABLE   0x0004u

#define YEF_SEC_CODE      1u
#define YEF_SEC_RODATA    2u
#define YEF_SEC_DATA      3u
#define YEF_SEC_RESOURCE  4u
#define YEF_SEC_BSS       5u

#define YEF_SEC_R 0x1u
#define YEF_SEC_W 0x2u
#define YEF_SEC_X 0x4u

static const uint8_t YEF_MAGIC[8] = {'Y', 'E', 'E', 'Y', 'E', 'F', '\r', '\n'};

static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint64_t rd64(const uint8_t *p) {
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}
static void wr16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static void wr64(uint8_t *p, uint64_t v) {
    wr32(p, (uint32_t)v); wr32(p + 4, (uint32_t)(v >> 32));
}

static uint64_t align_up(uint64_t v, uint64_t a) {
    return (v + a - 1u) & ~(a - 1u);
}

/* ------------------------------------------------------------------------- */
/* SHA-256 (FIPS 180-4)                                                      */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t buf[64];
    size_t buflen;
} Sha256;

static const uint32_t SHA256_K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static uint32_t rotr32(uint32_t x, unsigned n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_transform(Sha256 *ctx, const uint8_t block[64]) {
    uint32_t w[64], a, b, c, d, e, f, g, h;
    unsigned i;

    for (i = 0; i < 16u; i++) {
        w[i] = ((uint32_t)block[i * 4u] << 24) | ((uint32_t)block[i * 4u + 1u] << 16) |
               ((uint32_t)block[i * 4u + 2u] << 8) | block[i * 4u + 3u];
    }
    for (i = 16u; i < 64u; i++) {
        uint32_t s0 = rotr32(w[i - 15u], 7) ^ rotr32(w[i - 15u], 18) ^ (w[i - 15u] >> 3);
        uint32_t s1 = rotr32(w[i - 2u], 17) ^ rotr32(w[i - 2u], 19) ^ (w[i - 2u] >> 10);
        w[i] = w[i - 16u] + s0 + w[i - 7u] + s1;
    }
    a = ctx->state[0]; b = ctx->state[1]; c = ctx->state[2]; d = ctx->state[3];
    e = ctx->state[4]; f = ctx->state[5]; g = ctx->state[6]; h = ctx->state[7];
    for (i = 0; i < 64u; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t temp1 = h + S1 + ch + SHA256_K[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = S0 + maj;
        h = g; g = f; f = e; e = d + temp1;
        d = c; c = b; b = a; a = temp1 + temp2;
    }
    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

static void sha256_init(Sha256 *ctx) {
    ctx->state[0] = 0x6a09e667u; ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u; ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu; ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu; ctx->state[7] = 0x5be0cd19u;
    ctx->bitlen = 0;
    ctx->buflen = 0;
}

static void sha256_update(Sha256 *ctx, const uint8_t *data, size_t len) {
    size_t i;
    for (i = 0; i < len; i++) {
        ctx->buf[ctx->buflen++] = data[i];
        if (ctx->buflen == 64u) {
            sha256_transform(ctx, ctx->buf);
            ctx->bitlen += 512u;
            ctx->buflen = 0;
        }
    }
}

static void sha256_final(Sha256 *ctx, uint8_t out[32]) {
    uint64_t total_bits = ctx->bitlen + (uint64_t)ctx->buflen * 8u;
    size_t i;

    ctx->buf[ctx->buflen++] = 0x80u;
    if (ctx->buflen > 56u) {
        while (ctx->buflen < 64u) ctx->buf[ctx->buflen++] = 0;
        sha256_transform(ctx, ctx->buf);
        ctx->buflen = 0;
    }
    while (ctx->buflen < 56u) ctx->buf[ctx->buflen++] = 0;
    for (i = 0; i < 8u; i++) {
        ctx->buf[56u + i] = (uint8_t)(total_bits >> (56u - i * 8u));
    }
    sha256_transform(ctx, ctx->buf);
    for (i = 0; i < 8u; i++) {
        out[i * 4u] = (uint8_t)(ctx->state[i] >> 24);
        out[i * 4u + 1u] = (uint8_t)(ctx->state[i] >> 16);
        out[i * 4u + 2u] = (uint8_t)(ctx->state[i] >> 8);
        out[i * 4u + 3u] = (uint8_t)ctx->state[i];
    }
}

static void yef_content_digest(const uint8_t *data, size_t size, uint8_t out[32]) {
    Sha256 ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, data, 0x78u);       /* header before digest field */
    sha256_update(&ctx, data + 0x98u, size - 0x98u); /* timestamp + body */
    sha256_final(&ctx, out);
}

/* ------------------------------------------------------------------------- */
/* Parsed representation and validation                                      */
/* ------------------------------------------------------------------------- */

typedef struct {
    uint32_t name_off;
    uint32_t type;
    uint32_t flags;
    uint32_t alignment;
    uint64_t rva;
    uint64_t vsize;
    uint64_t foff;
    uint64_t fsize;
    char name[24];
} YefSection;

typedef struct {
    const uint8_t *data;
    size_t size;
    uint16_t format_major, format_minor, abi_version, image_type, arch, flags;
    uint64_t entry_rva, image_base, image_size;
    uint32_t section_count, capabilities;
    uint64_t string_off, string_size;
    uint64_t manifest_off, manifest_size;
    uint64_t signature_off, signature_size;
    uint64_t file_size, build_timestamp;
    uint8_t digest[32];
    YefSection sections[YEF_MAX_SECTIONS];
    const uint8_t *strings;
    const uint8_t *manifest;
    uint64_t end_of_metadata;
} YefParsed;

static int overlap(uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
    return a < d && c < b;
}

static int manifest_has_key(const uint8_t *m, uint64_t n, const char *key) {
    uint64_t i = 0;
    size_t klen = strlen(key);
    while (i < n) {
        uint64_t start = i;
        while (i < n && m[i] != '\n') i++;
        {
            uint64_t len = i - start;
            if (len >= klen && memcmp(m + start, key, klen) == 0) return 1;
        }
        if (i < n) i++;
    }
    return 0;
}

static int parse_yef(const uint8_t *data, size_t size, YefParsed *p, char *err, size_t errcap) {
    uint32_t i, j;
    uint64_t sec_table_end, expected_digest[32];
    int has_code = 0;

#define FAIL(...) do { snprintf(err, errcap, __VA_ARGS__); return 0; } while (0)
    memset(p, 0, sizeof(*p));
    p->data = data;
    p->size = size;
    if (size < YEF_HEADER_SIZE) FAIL("file is smaller than the 160-byte YEF header");
    if (size > YEF_MAX_FILE_SIZE) FAIL("file exceeds the 64 MiB host-tool validation limit");
    if (memcmp(data, YEF_MAGIC, 8u) != 0) FAIL("bad magic: not a YEF image");
    if (rd32(data + 0x08) != YEF_HEADER_SIZE) FAIL("unsupported header_size (must be 160)");
    p->format_major = rd16(data + 0x0C);
    p->format_minor = rd16(data + 0x0E);
    p->abi_version = rd16(data + 0x10);
    p->image_type = rd16(data + 0x12);
    p->arch = rd16(data + 0x14);
    p->flags = rd16(data + 0x16);
    p->entry_rva = rd64(data + 0x18);
    p->image_base = rd64(data + 0x20);
    p->image_size = rd64(data + 0x28);
    p->section_count = rd32(data + 0x30);
    p->string_off = rd64(data + 0x38);
    p->string_size = rd64(data + 0x40);
    p->manifest_off = rd64(data + 0x48);
    p->manifest_size = rd64(data + 0x50);
    p->signature_off = rd64(data + 0x58);
    p->signature_size = rd64(data + 0x60);
    p->file_size = rd64(data + 0x68);
    p->capabilities = rd32(data + 0x70);
    memcpy(p->digest, data + 0x78, 32u);
    p->build_timestamp = rd64(data + 0x98);

    if (p->format_major != YEF_FORMAT_MAJOR || p->format_minor > YEF_FORMAT_MINOR) {
        FAIL("unsupported format version %u.%u (this tool reads 1.0)",
             (unsigned)p->format_major, (unsigned)p->format_minor);
    }
    if (p->abi_version != YEF_ABI_VERSION) FAIL("unsupported abi_version %u", (unsigned)p->abi_version);
    if (p->image_type != YEF_IMAGE_EXECUTABLE && p->image_type != YEF_IMAGE_SHARED) {
        FAIL("unsupported image_type %u", (unsigned)p->image_type);
    }
    if (p->arch != YEF_ARCH_X86_64) FAIL("unsupported architecture id 0x%04x (expected 0x8664 x86-64)", (unsigned)p->arch);
    if ((p->flags & ~0x0007u) != 0u) FAIL("unknown header flags 0x%04x", (unsigned)p->flags);
    if (rd32(data + 0x74) != 0u) FAIL("reserved header field is non-zero");
    if (p->file_size != (uint64_t)size) FAIL("header file_size (%llu) does not match actual size (%zu)",
                                                (unsigned long long)p->file_size, size);
    if (p->section_count == 0u || p->section_count > YEF_MAX_SECTIONS) FAIL("invalid section_count %u (max 64)", p->section_count);
    if (rd32(data + 0x34) != YEF_HEADER_SIZE) FAIL("section_table_offset must be 160");
    sec_table_end = YEF_HEADER_SIZE + (uint64_t)p->section_count * YEF_SECTION_SIZE;
    if (sec_table_end > size) FAIL("section table extends past end of file");
    if (p->image_base == 0u || (p->image_base & 0xFFFu) != 0u) FAIL("image_base must be non-zero and 4 KiB aligned");
    if (p->image_size == 0u || (p->image_size & 0xFFFu) != 0u) FAIL("image_size must be a non-zero 4 KiB multiple");
    if (p->image_size > (1ULL << 40)) FAIL("image_size is unreasonably large");
    if (p->image_base + p->image_size < p->image_base) FAIL("image range overflows 64 bits");

    if (p->string_size == 0u || p->string_off < sec_table_end ||
        p->string_off > size || p->string_size > size - p->string_off) FAIL("string table is out of bounds");
    if (data[p->string_off + p->string_size - 1u] != 0u) FAIL("string table is not NUL terminated");
    p->strings = data + p->string_off;
    if (p->manifest_size == 0u || p->manifest_off < sec_table_end ||
        p->manifest_off > size || p->manifest_size > size - p->manifest_off) FAIL("manifest is out of bounds");
    p->manifest = data + p->manifest_off;
    if (memchr(p->manifest, 0, (size_t)p->manifest_size) != NULL) FAIL("manifest contains NUL bytes");
    if (!manifest_has_key(p->manifest, p->manifest_size, "format=yef-manifest/1")) FAIL("manifest is missing format=yef-manifest/1");
    if (!manifest_has_key(p->manifest, p->manifest_size, "name=")) FAIL("manifest is missing name=");
    if (!manifest_has_key(p->manifest, p->manifest_size, "version=")) FAIL("manifest is missing version=");

    if ((p->flags & YEF_FLAG_SIGNED) != 0u) {
        if (p->signature_size < 88u || p->signature_off < sec_table_end ||
            p->signature_off > size || p->signature_size > size - p->signature_off) {
            FAIL("signed flag is set but the signature record is missing or out of bounds");
        }
        if (memcmp(data + p->signature_off, "YEEYSIG1", 8u) != 0) FAIL("bad signature record magic");
        if (rd16(data + p->signature_off + 8u) != 1u) FAIL("unsupported signature algorithm id");
    } else if (p->signature_off != 0u || p->signature_size != 0u) {
        FAIL("signature fields are non-zero on an unsigned image");
    }
    if ((p->flags & YEF_FLAG_SIGNED) && (p->flags & YEF_FLAG_DEV_UNSIGNED)) {
        FAIL("image cannot be both signed and unsigned-developer");
    }

    for (i = 0; i < p->section_count; i++) {
        const uint8_t *e = data + YEF_HEADER_SIZE + (uint64_t)i * YEF_SECTION_SIZE;
        YefSection *s = &p->sections[i];
        uint32_t name_off = rd32(e + 0);
        uint64_t rva_end, f_end;

        memset(s, 0, sizeof(*s));
        s->name_off = name_off;
        s->type = rd32(e + 4);
        s->rva = rd64(e + 8);
        s->vsize = rd64(e + 16);
        s->foff = rd64(e + 24);
        s->fsize = rd64(e + 32);
        s->flags = rd32(e + 40);
        s->alignment = rd32(e + 44);

        if (s->type < YEF_SEC_CODE || s->type > YEF_SEC_BSS) FAIL("section %u has invalid type %u", i, s->type);
        if ((s->flags & ~(YEF_SEC_R | YEF_SEC_W | YEF_SEC_X)) != 0u) FAIL("section %u has unknown permission flags", i);
        if (!(s->alignment >= 16u && s->alignment <= (1u << 21) && (s->alignment & (s->alignment - 1u)) == 0u)) {
            FAIL("section %u has invalid alignment", i);
        }
        if (name_off >= p->string_size) FAIL("section %u name offset is outside the string table", i);
        {
            uint64_t pos = name_off;
            size_t k = 0;
            while (pos < p->string_size && p->strings[pos] != 0u) {
                if (k + 1u < sizeof(s->name)) s->name[k++] = (char)p->strings[pos];
                pos++;
            }
            if (pos >= p->string_size) FAIL("section %u name is not NUL terminated", i);
            s->name[k] = '\0';
        }
        if (s->name[0] == '\0') FAIL("section %u has an empty name", i);
        if (s->vsize == 0u) FAIL("section %u has zero virtual size", i);
        if (s->rva + s->vsize < s->rva || s->rva + s->vsize > p->image_size) FAIL("section %u virtual range exceeds image_size", i);
        if ((s->rva & (s->alignment - 1u)) != 0u) FAIL("section %u RVA is not aligned", i);
        if (s->type == YEF_SEC_CODE) {
            has_code = 1;
            if ((s->flags & YEF_SEC_X) == 0u) FAIL("code section %u is not executable", i);
            if ((s->flags & YEF_SEC_W) != 0u) FAIL("code section %u must not be writable", i);
        } else if ((s->flags & YEF_SEC_X) != 0u) {
            FAIL("non-code section %u is marked executable", i);
        }
        if (s->type == YEF_SEC_BSS) {
            if (s->fsize != 0u) FAIL("BSS section %u has file data", i);
        } else {
            if (s->fsize == 0u || s->fsize > s->vsize) FAIL("section %u has invalid file size", i);
            if (s->foff < YEF_HEADER_SIZE || s->foff > size || s->fsize > size - s->foff) FAIL("section %u file data is out of bounds", i);
            if (s->foff < sec_table_end) FAIL("section %u overlaps the header table", i);
            if (overlap(s->foff, s->foff + s->fsize, p->string_off, p->string_off + p->string_size)) FAIL("section %u overlaps string table", i);
            if (overlap(s->foff, s->foff + s->fsize, p->manifest_off, p->manifest_off + p->manifest_size)) FAIL("section %u overlaps manifest", i);
            if (p->signature_size && overlap(s->foff, s->foff + s->fsize, p->signature_off, p->signature_off + p->signature_size)) FAIL("section %u overlaps signature record", i);
            f_end = s->foff + s->fsize;
            (void)f_end;
        }
        rva_end = s->rva + s->vsize;
        for (j = 0; j < i; j++) {
            const YefSection *o = &p->sections[j];
            if (overlap(s->rva, rva_end, o->rva, o->rva + o->vsize)) FAIL("sections %u and %u overlap in virtual memory", j, i);
            if (s->fsize && o->fsize && overlap(s->foff, s->foff + s->fsize, o->foff, o->foff + o->fsize)) FAIL("sections %u and %u overlap in the file", j, i);
        }
    }
    if (!has_code) FAIL("image has no code section");
    if (p->image_type == YEF_IMAGE_EXECUTABLE) {
        int entry_ok = 0;
        for (i = 0; i < p->section_count; i++) {
            const YefSection *s = &p->sections[i];
            if (s->type == YEF_SEC_CODE && p->entry_rva >= s->rva && p->entry_rva < s->rva + s->vsize) entry_ok = 1;
        }
        if (!entry_ok) FAIL("entry_rva 0x%llx is outside every code section", (unsigned long long)p->entry_rva);
    }
    if (p->signature_size && (p->signature_off < sec_table_end ||
        overlap(p->signature_off, p->signature_off + p->signature_size, p->string_off, p->string_off + p->string_size) ||
        overlap(p->signature_off, p->signature_off + p->signature_size, p->manifest_off, p->manifest_off + p->manifest_size))) {
        FAIL("signature record overlaps metadata");
    }
    p->end_of_metadata = sec_table_end;
    if (p->string_off + p->string_size > p->end_of_metadata) p->end_of_metadata = p->string_off + p->string_size;
    if (p->manifest_off + p->manifest_size > p->end_of_metadata) p->end_of_metadata = p->manifest_off + p->manifest_size;

    yef_content_digest(data, size, (uint8_t *)expected_digest);
    if (memcmp(expected_digest, p->digest, 32u) != 0) FAIL("content digest mismatch (file is corrupted or modified)");
    return 1;
#undef FAIL
}

/* ------------------------------------------------------------------------- */
/* Host file helpers                                                         */
/* ------------------------------------------------------------------------- */

static uint8_t *read_whole_file(const char *path, size_t *size_out, char *err, size_t errcap) {
    FILE *f = fopen(path, "rb");
    long len;
    uint8_t *buf;
    if (!f) {
        snprintf(err, errcap, "cannot open %s: %s", path, strerror(errno));
        return NULL;
    }
    if (fseek(f, 0, SEEK_END) != 0 || (len = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
        snprintf(err, errcap, "cannot determine size of %s", path);
        fclose(f);
        return NULL;
    }
    if ((uint64_t)len > YEF_MAX_FILE_SIZE) {
        snprintf(err, errcap, "%s exceeds the 64 MiB host-tool limit", path);
        fclose(f);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)len + 1u);
    if (!buf) {
        snprintf(err, errcap, "out of memory reading %s", path);
        fclose(f);
        return NULL;
    }
    if (len > 0 && fread(buf, 1u, (size_t)len, f) != (size_t)len) {
        snprintf(err, errcap, "short read on %s", path);
        free(buf);
        fclose(f);
        return NULL;
    }
    buf[len] = 0;
    fclose(f);
    *size_out = (size_t)len;
    return buf;
}

static int write_whole_file(const char *path, const uint8_t *buf, size_t size, char *err, size_t errcap) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        snprintf(err, errcap, "cannot create %s: %s", path, strerror(errno));
        return 0;
    }
    if (size > 0 && fwrite(buf, 1u, size, f) != size) {
        snprintf(err, errcap, "write failed for %s", path);
        fclose(f);
        return 0;
    }
    if (fclose(f) != 0) {
        snprintf(err, errcap, "close failed for %s", path);
        return 0;
    }
    return 1;
}

static void print_hex(const uint8_t *p, size_t n) {
    size_t i;
    for (i = 0; i < n; i++) printf("%02x", p[i]);
}

static void print_digest(const uint8_t d[32]) {
    print_hex(d, 32u);
}

static const char *section_type_name(uint32_t type) {
    switch (type) {
    case YEF_SEC_CODE: return "code";
    case YEF_SEC_RODATA: return "rodata";
    case YEF_SEC_DATA: return "data";
    case YEF_SEC_RESOURCE: return "resource";
    case YEF_SEC_BSS: return "bss";
    default: return "unknown";
    }
}

/* ------------------------------------------------------------------------- */
/* Commands                                                                  */
/* ------------------------------------------------------------------------- */

static void print_usage(FILE *f) {
    fprintf(f,
        "YEF host tool 0.1.0 -- YeeYeeOS Executable Format\n"
        "usage:\n"
        "  yef create <out.yee> --code <file> [--resource <file>] [--manifest <file>]\n"
        "             [--name <name>] [--version <ver>] [--capabilities <hex>]\n"
        "             [--entry-rva <hex>] [--image-base <hex>]\n"
        "  yef inspect <file.yee>\n"
        "  yef verify <file.yee>\n"
        "  yef extract <file.yee> --code <out> [--manifest <out>] [--resource <out>]\n"
        "  yef version\n");
}

static int cmd_inspect(const char *path) {
    size_t size = 0;
    char err[256];
    uint8_t *data = read_whole_file(path, &size, err, sizeof(err));
    YefParsed p;
    uint32_t i;

    if (!data) { fprintf(stderr, "error: %s\n", err); return 2; }
    if (!parse_yef(data, size, &p, err, sizeof(err))) {
        fprintf(stderr, "INVALID: %s\n", err);
        free(data);
        return 2;
    }
    printf("YEF image: %s (%zu bytes)\n", path, size);
    printf("  format: YEF %u.%u (draft), ABI %u, header 160 bytes\n",
           (unsigned)p.format_major, (unsigned)p.format_minor, (unsigned)p.abi_version);
    printf("  image: %s, architecture 0x%04x (x86-64), flags 0x%04x\n",
           p.image_type == YEF_IMAGE_EXECUTABLE ? "executable" : "shared-library",
           (unsigned)p.arch, (unsigned)p.flags);
    printf("  image_base: 0x%llx, image_size: 0x%llx, entry_rva: 0x%llx\n",
           (unsigned long long)p.image_base, (unsigned long long)p.image_size,
           (unsigned long long)p.entry_rva);
    printf("  capabilities: 0x%08x, build_timestamp: %llu\n",
           (unsigned)p.capabilities, (unsigned long long)p.build_timestamp);
    printf("  sections: %u\n", p.section_count);
    for (i = 0; i < p.section_count; i++) {
        const YefSection *s = &p.sections[i];
        printf("    [%u] %-8s %-8s rva=0x%llx vsize=0x%llx file=0x%llx+0x%llx flags=%c%c%c align=%u\n",
               i, s->name, section_type_name(s->type),
               (unsigned long long)s->rva, (unsigned long long)s->vsize,
               (unsigned long long)s->foff, (unsigned long long)s->fsize,
               (s->flags & YEF_SEC_R) ? 'R' : '-', (s->flags & YEF_SEC_W) ? 'W' : '-',
               (s->flags & YEF_SEC_X) ? 'X' : '-', (unsigned)s->alignment);
    }
    printf("  manifest: offset=%llu size=%llu\n",
           (unsigned long long)p.manifest_off, (unsigned long long)p.manifest_size);
    printf("  content_sha256: "); print_digest(p.digest); printf("\n");
    printf("  integrity: OK (SHA-256 matches)\n");
    if (p.flags & YEF_FLAG_SIGNED) {
        printf("  signatures: 1 record, algorithm Ed25519 (id 1)\n");
        printf("  trust: SIGNED-UNAVAILABLE -- signature verifier is not implemented in 0.1.0\n");
    } else {
        printf("  signatures: none\n");
        printf("  trust: %s\n", (p.flags & YEF_FLAG_DEV_UNSIGNED)
               ? "UNSIGNED-DEVELOPER (requires developer mode; not trusted for release)"
               : "UNSPECIFIED (not trusted)");
    }
    printf("--- manifest ---\n");
    fwrite(p.manifest, 1u, (size_t)p.manifest_size, stdout);
    if (p.manifest[p.manifest_size - 1u] != '\n') printf("\n");
    free(data);
    return 0;
}

static int cmd_verify(const char *path) {
    size_t size = 0;
    char err[256];
    uint8_t *data = read_whole_file(path, &size, err, sizeof(err));
    YefParsed p;
    int rc = 0;

    if (!data) { fprintf(stderr, "error: %s\n", err); return 2; }
    if (!parse_yef(data, size, &p, err, sizeof(err))) {
        fprintf(stderr, "INVALID: %s\n", err);
        printf("status: INVALID\n");
        free(data);
        return 2;
    }
    printf("integrity: OK (SHA-256 matches)\n");
    if (p.flags & YEF_FLAG_SIGNED) {
        printf("status: SIGNED_UNAVAILABLE (signature verification is not implemented; image not accepted)\n");
        rc = 3;
    } else if (!(p.flags & YEF_FLAG_DEV_UNSIGNED)) {
        printf("status: UNTRUSTED (unsigned and not marked developer-unsigned)\n");
        rc = 2;
    } else {
        printf("status: OK (unsigned developer image; integrity verified, not signed)\n");
        rc = 0;
    }
    free(data);
    return rc;
}

static int ensure_newline(const uint8_t *in, size_t in_size, uint8_t **out, size_t *out_size) {
    uint8_t *buf = (uint8_t *)malloc(in_size + 2u);
    if (!buf) return 0;
    memcpy(buf, in, in_size);
    if (in_size == 0 || in[in_size - 1u] != '\n') buf[in_size++] = '\n';
    buf[in_size] = 0;
    *out = buf;
    *out_size = in_size;
    return 1;
}

static int cmd_create(int argc, char **argv) {
    const char *out_path = argv[2];
    const char *code_path = NULL, *resource_path = NULL, *manifest_path = NULL;
    const char *name = NULL, *version = "0.1.0";
    uint32_t capabilities = 0u;
    int have_entry = 0;
    uint64_t entry_rva = 0x1000ULL;
    uint64_t image_base = 0x400000ULL;
    uint8_t *code = NULL, *resource = NULL, *manifest = NULL;
    size_t code_size = 0, resource_size = 0, manifest_size = 0;
    char err[256];
    int i;
    uint64_t code_rva = 0x1000ULL, resource_rva = 0, image_size, code_foff, resource_foff = 0;
    uint64_t strings_off, strings_size, manifest_off, total, sec_table_end;
    uint8_t *strings, *file = NULL;
    static const char str_text[] = ".text";
    static const char str_rsrc[] = ".rsrc";
    uint64_t timestamp = 0;
    uint8_t digest[32];

    if (argc < 4) { print_usage(stderr); return 2; }
    for (i = 3; i < argc; i++) {
        const char *a = argv[i];
        const char *v;
        if (i + 1 >= argc) { fprintf(stderr, "error: option %s needs a value\n", a); return 2; }
        v = argv[++i];
        if (strcmp(a, "--code") == 0) code_path = v;
        else if (strcmp(a, "--resource") == 0) resource_path = v;
        else if (strcmp(a, "--manifest") == 0) manifest_path = v;
        else if (strcmp(a, "--name") == 0) name = v;
        else if (strcmp(a, "--version") == 0) version = v;
        else if (strcmp(a, "--capabilities") == 0) capabilities = (uint32_t)strtoul(v, NULL, 0);
        else if (strcmp(a, "--entry-rva") == 0) { entry_rva = strtoull(v, NULL, 0); have_entry = 1; }
        else if (strcmp(a, "--image-base") == 0) image_base = strtoull(v, NULL, 0);
        else { fprintf(stderr, "error: unknown option %s\n", a); return 2; }
    }
    if (!code_path) { fprintf(stderr, "error: --code <file> is required\n"); return 2; }
    if (image_base == 0u || (image_base & 0xFFFu) != 0u) {
        fprintf(stderr, "error: --image-base must be a non-zero 4 KiB multiple\n");
        return 2;
    }
    {
        const char *epoch = getenv("SOURCE_DATE_EPOCH");
        if (epoch && *epoch) timestamp = strtoull(epoch, NULL, 10);
    }

    code = read_whole_file(code_path, &code_size, err, sizeof(err));
    if (!code) { fprintf(stderr, "error: %s\n", err); return 2; }
    if (code_size == 0) { fprintf(stderr, "error: code file is empty\n"); free(code); return 2; }
    if (code_size > (16u * 1024u * 1024u)) { fprintf(stderr, "error: code payload exceeds 16 MiB\n"); free(code); return 2; }
    if (resource_path) {
        resource = read_whole_file(resource_path, &resource_size, err, sizeof(err));
        if (!resource) { fprintf(stderr, "error: %s\n", err); free(code); return 2; }
        if (resource_size == 0) { fprintf(stderr, "error: resource file is empty\n"); free(code); free(resource); return 2; }
        resource_rva = align_up(code_rva + (uint64_t)code_size, 4096ULL);
        image_size = align_up(resource_rva + (uint64_t)resource_size, 4096ULL);
    } else {
        image_size = align_up(code_rva + (uint64_t)code_size, 4096ULL);
    }
    if (!have_entry) entry_rva = code_rva;
    if (entry_rva < code_rva || entry_rva >= code_rva + code_size) {
        fprintf(stderr, "error: --entry-rva must point inside the code section [0x%llx, 0x%llx)\n",
                (unsigned long long)code_rva, (unsigned long long)(code_rva + code_size));
        free(code); free(resource); return 2;
    }

    if (manifest_path) {
        uint8_t *raw = NULL;
        size_t raw_size = 0;
        raw = read_whole_file(manifest_path, &raw_size, err, sizeof(err));
        if (!raw) { fprintf(stderr, "error: %s\n", err); free(code); free(resource); return 2; }
        if (!ensure_newline(raw, raw_size, &manifest, &manifest_size)) {
            fprintf(stderr, "error: out of memory\n"); free(raw); free(code); free(resource); return 2;
        }
        free(raw);
    } else {
        char mbuf[1024];
        const char *base_name = strrchr(out_path, '/');
        const char *safe_name = name ? name : (base_name ? base_name + 1 : out_path);
        int n = snprintf(mbuf, sizeof(mbuf),
                         "format=yef-manifest/1\n"
                         "name=%s\n"
                         "version=%s\n"
                         "publisher=YeeYeeOS SDK developer build\n"
                         "architecture=x86-64\n"
                         "trust=unsigned-developer\n"
                         "capabilities=0x%08x\n"
                         "entry_rva=0x%llx\n"
                         "dependencies=\n",
                         safe_name, version, (unsigned)capabilities, (unsigned long long)entry_rva);
        if (n <= 0 || (size_t)n >= sizeof(mbuf)) { fprintf(stderr, "error: manifest too long\n"); free(code); free(resource); return 2; }
        manifest = (uint8_t *)malloc((size_t)n + 1u);
        if (!manifest) { fprintf(stderr, "error: out of memory\n"); free(code); free(resource); return 2; }
        memcpy(manifest, mbuf, (size_t)n + 1u);
        manifest_size = (size_t)n;
    }

    sec_table_end = YEF_HEADER_SIZE + (resource_path ? 2ULL : 1ULL) * YEF_SECTION_SIZE;
    strings_size = sizeof(str_text) + (resource_path ? sizeof(str_rsrc) : 0u);
    strings_off = align_up(sec_table_end, 8ULL);
    manifest_off = align_up(strings_off + strings_size, 8ULL);
    code_foff = align_up(manifest_off + manifest_size, 16ULL);
    if (resource_path) resource_foff = align_up(code_foff + code_size, 16ULL);
    total = align_up((resource_path ? resource_foff + resource_size : code_foff + code_size), 16ULL);
    if (total > YEF_MAX_FILE_SIZE) { fprintf(stderr, "error: resulting image exceeds 64 MiB\n"); free(code); free(resource); free(manifest); return 2; }

    file = (uint8_t *)calloc(1u, (size_t)total);
    strings = (uint8_t *)calloc(1u, (size_t)strings_size);
    if (!file || !strings) { fprintf(stderr, "error: out of memory\n"); free(file); free(strings); free(code); free(resource); free(manifest); return 2; }
    memcpy(file, YEF_MAGIC, 8u);
    wr32(file + 0x08, YEF_HEADER_SIZE);
    wr16(file + 0x0C, YEF_FORMAT_MAJOR);
    wr16(file + 0x0E, YEF_FORMAT_MINOR);
    wr16(file + 0x10, YEF_ABI_VERSION);
    wr16(file + 0x12, YEF_IMAGE_EXECUTABLE);
    wr16(file + 0x14, YEF_ARCH_X86_64);
    wr16(file + 0x16, YEF_FLAG_DEV_UNSIGNED);
    wr64(file + 0x18, entry_rva);
    wr64(file + 0x20, image_base);
    wr64(file + 0x28, image_size);
    wr32(file + 0x30, resource_path ? 2u : 1u);
    wr32(file + 0x34, YEF_HEADER_SIZE);
    wr64(file + 0x38, strings_off);
    wr64(file + 0x40, strings_size);
    wr64(file + 0x48, manifest_off);
    wr64(file + 0x50, manifest_size);
    wr64(file + 0x58, 0u);
    wr64(file + 0x60, 0u);
    wr64(file + 0x68, total);
    wr32(file + 0x70, capabilities);
    wr32(file + 0x74, 0u);
    wr64(file + 0x98, timestamp);

    memcpy(strings, str_text, sizeof(str_text));
    if (resource_path) memcpy(strings + sizeof(str_text), str_rsrc, sizeof(str_rsrc));
    memcpy(file + strings_off, strings, (size_t)strings_size);
    memcpy(file + manifest_off, manifest, manifest_size);
    memcpy(file + code_foff, code, code_size);
    if (resource_path) memcpy(file + resource_foff, resource, resource_size);

    {
        uint8_t *e = file + YEF_HEADER_SIZE;
        wr32(e + 0, 0u);
        wr32(e + 4, YEF_SEC_CODE);
        wr64(e + 8, code_rva);
        wr64(e + 16, (uint64_t)code_size);
        wr64(e + 24, code_foff);
        wr64(e + 32, (uint64_t)code_size);
        wr32(e + 40, YEF_SEC_R | YEF_SEC_X);
        wr32(e + 44, 4096u);
        if (resource_path) {
            e += YEF_SECTION_SIZE;
            wr32(e + 0, (uint32_t)sizeof(str_text));
            wr32(e + 4, YEF_SEC_RESOURCE);
            wr64(e + 8, resource_rva);
            wr64(e + 16, (uint64_t)resource_size);
            wr64(e + 24, resource_foff);
            wr64(e + 32, (uint64_t)resource_size);
            wr32(e + 40, YEF_SEC_R);
            wr32(e + 44, 4096u);
        }
    }
    yef_content_digest(file, (size_t)total, digest);
    memcpy(file + 0x78, digest, 32u);

    {
        YefParsed check;
        if (!parse_yef(file, (size_t)total, &check, err, sizeof(err))) {
            fprintf(stderr, "internal error: generated image failed validation: %s\n", err);
            free(file); free(strings); free(code); free(resource); free(manifest); return 2;
        }
    }
    if (!write_whole_file(out_path, file, (size_t)total, err, sizeof(err))) {
        fprintf(stderr, "error: %s\n", err);
        free(file); free(strings); free(code); free(resource); free(manifest); return 2;
    }
    printf("created %s (%llu bytes, %u section%s, unsigned developer image)\n",
           out_path, (unsigned long long)total, resource_path ? 2u : 1u, resource_path ? "s" : "");
    printf("content_sha256: "); print_digest(digest); printf("\n");
    free(file); free(strings); free(code); free(resource); free(manifest);
    return 0;
}

static int cmd_extract(int argc, char **argv) {
    const char *path = argv[2];
    const char *code_out = NULL, *manifest_out = NULL, *resource_out = NULL;
    uint8_t *data = NULL;
    size_t size = 0;
    YefParsed p;
    const YefSection *code_sec = NULL, *resource_sec = NULL;
    char err[256];
    uint32_t si;
    int i;

    for (i = 3; i < argc; i++) {
        if (i + 1 >= argc) { fprintf(stderr, "error: option %s needs a value\n", argv[i]); return 2; }
        if (strcmp(argv[i], "--code") == 0) code_out = argv[++i];
        else if (strcmp(argv[i], "--manifest") == 0) manifest_out = argv[++i];
        else if (strcmp(argv[i], "--resource") == 0) resource_out = argv[++i];
        else { fprintf(stderr, "error: unknown option %s\n", argv[i]); return 2; }
    }
    if (!code_out && !manifest_out && !resource_out) { print_usage(stderr); return 2; }
    data = read_whole_file(path, &size, err, sizeof(err));
    if (!data) { fprintf(stderr, "error: %s\n", err); return 2; }
    if (!parse_yef(data, size, &p, err, sizeof(err))) { fprintf(stderr, "INVALID: %s\n", err); free(data); return 2; }
    if (p.flags & YEF_FLAG_SIGNED) {
        fprintf(stderr, "error: signed image cannot be accepted: signature verifier is not implemented\n");
        free(data);
        return 3;
    }
    for (si = 0; si < p.section_count; si++) {
        if (p.sections[si].type == YEF_SEC_CODE && !code_sec) code_sec = &p.sections[si];
        if (p.sections[si].type == YEF_SEC_RESOURCE && !resource_sec) resource_sec = &p.sections[si];
    }
    if (code_out) {
        if (!code_sec) { fprintf(stderr, "error: image has no code section\n"); free(data); return 2; }
        if (!write_whole_file(code_out, data + code_sec->foff, (size_t)code_sec->fsize, err, sizeof(err))) {
            fprintf(stderr, "error: %s\n", err); free(data); return 2;
        }
        printf("extracted code section -> %s (%llu bytes)\n", code_out, (unsigned long long)code_sec->fsize);
    }
    if (manifest_out) {
        if (!write_whole_file(manifest_out, p.manifest, (size_t)p.manifest_size, err, sizeof(err))) {
            fprintf(stderr, "error: %s\n", err); free(data); return 2;
        }
        printf("extracted manifest -> %s (%llu bytes)\n", manifest_out, (unsigned long long)p.manifest_size);
    }
    if (resource_out) {
        if (!resource_sec) { fprintf(stderr, "error: image has no resource section\n"); free(data); return 2; }
        if (!write_whole_file(resource_out, data + resource_sec->foff, (size_t)resource_sec->fsize, err, sizeof(err))) {
            fprintf(stderr, "error: %s\n", err); free(data); return 2;
        }
        printf("extracted resource section -> %s (%llu bytes)\n", resource_out, (unsigned long long)resource_sec->fsize);
    }
    free(data);
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { print_usage(stderr); return 2; }
    if (strcmp(argv[1], "version") == 0) {
        printf("yef 0.1.0 -- YEF 1.0-draft host tool\n");
        return 0;
    }
    if (strcmp(argv[1], "create") == 0) return cmd_create(argc, argv);
    if (strcmp(argv[1], "inspect") == 0 && argc == 3) return cmd_inspect(argv[2]);
    if (strcmp(argv[1], "verify") == 0 && argc == 3) return cmd_verify(argv[2]);
    if (strcmp(argv[1], "extract") == 0 && argc >= 3) return cmd_extract(argc, argv);
    print_usage(stderr);
    return 2;
}
