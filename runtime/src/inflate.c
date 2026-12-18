#include "ddragon/rom_set.h"
#include <string.h>

/* Minimal, self-contained RFC 1951 raw DEFLATE decompressor */

typedef struct {
    const uint8_t *src;
    size_t         src_len;
    size_t         byte_pos;
    uint32_t       bit_buf;
    int            bit_cnt;
} BitReader;

static bool br_ensure(BitReader *br, int n) {
    while (br->bit_cnt < n) {
        if (br->byte_pos >= br->src_len) {
            return false;
        }
        br->bit_buf |= ((uint32_t)br->src[br->byte_pos++]) << br->bit_cnt;
        br->bit_cnt += 8;
    }
    return true;
}

static int br_read_bits(BitReader *br, int n) {
    if (n == 0) return 0;
    if (!br_ensure(br, n)) return -1;
    int val = (int)(br->bit_buf & ((1u << n) - 1u));
    br->bit_buf >>= n;
    br->bit_cnt -= n;
    return val;
}

static void br_align_byte(BitReader *br) {
    int drop = br->bit_cnt & 7;
    br->bit_buf >>= drop;
    br->bit_cnt -= drop;
}

#define MAX_BITS 15
#define MAX_SYMS 320

typedef struct {
    uint16_t count[MAX_BITS + 1];
    uint16_t sym[MAX_SYMS];
} HuffTable;

static bool huff_build(HuffTable *t, const uint8_t *lengths, int num_syms) {
    uint16_t offs[MAX_BITS + 1];
    memset(t->count, 0, sizeof(t->count));
    for (int i = 0; i < num_syms; i++) {
        if (lengths[i] > MAX_BITS) return false;
        t->count[lengths[i]]++;
    }
    t->count[0] = 0;
    uint16_t sum = 0;
    for (int b = 1; b <= MAX_BITS; b++) {
        offs[b] = sum;
        sum = (uint16_t)(sum + t->count[b]);
    }
    for (int i = 0; i < num_syms; i++) {
        if (lengths[i] != 0) {
            t->sym[offs[lengths[i]]++] = (uint16_t)i;
        }
    }
    return true;
}

static int huff_decode(BitReader *br, const HuffTable *t) {
    int code = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len <= MAX_BITS; len++) {
        int bit = br_read_bits(br, 1);
        if (bit < 0) return -1;
        code |= bit;
        int cnt = t->count[len];
        if (code - cnt < first) {
            return t->sym[index + (code - first)];
        }
        index += cnt;
        first = (first + cnt) << 1;
        code <<= 1;
    }
    return -1;
}

bool dd_inflate_raw(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len) {
    static const uint16_t len_base[29] = {
        3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,
        35,43,51,59,67,83,99,115,131,163,195,227,258
    };
    static const uint8_t len_extra[29] = {
        0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,
        3,3,3,3,4,4,4,4,5,5,5,5,0
    };
    static const uint16_t dist_base[30] = {
        1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,
        257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577
    };
    static const uint8_t dist_extra[30] = {
        0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,
        7,7,8,8,9,9,10,10,11,11,12,12,13,13
    };
    static const uint8_t clen_order[19] = {
        16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15
    };

    BitReader br = { src, src_len, 0, 0, 0 };
    size_t out_pos = 0;

    for (;;) {
        int bfinal = br_read_bits(&br, 1);
        int btype = br_read_bits(&br, 2);
        if (bfinal < 0 || btype < 0) return false;

        if (btype == 0) {
            br_align_byte(&br);
            int lo = br_read_bits(&br, 8);
            int hi = br_read_bits(&br, 8);
            int nlo = br_read_bits(&br, 8);
            int nhi = br_read_bits(&br, 8);
            if (lo < 0 || hi < 0 || nlo < 0 || nhi < 0) return false;
            uint16_t len = (uint16_t)(lo | (hi << 8));
            uint16_t nlen = (uint16_t)(nlo | (nhi << 8));
            if ((uint16_t)(len ^ nlen) != 0xFFFFu) return false;
            if (out_pos + len > dst_len) return false;
            for (uint16_t i = 0; i < len; i++) {
                int b = br_read_bits(&br, 8);
                if (b < 0) return false;
                dst[out_pos++] = (uint8_t)b;
            }
        } else if (btype == 1 || btype == 2) {
            HuffTable lit_tab, dist_tab;
            uint8_t lengths[320];

            if (btype == 1) {
                int i = 0;
                for (; i <= 143; i++) lengths[i] = 8;
                for (; i <= 255; i++) lengths[i] = 9;
                for (; i <= 279; i++) lengths[i] = 7;
                for (; i <= 287; i++) lengths[i] = 8;
                huff_build(&lit_tab, lengths, 288);
                for (i = 0; i < 32; i++) lengths[i] = 5;
                huff_build(&dist_tab, lengths, 32);
            } else {
                int hlit = br_read_bits(&br, 5);
                int hdist = br_read_bits(&br, 5);
                int hclen = br_read_bits(&br, 4);
                if (hlit < 0 || hdist < 0 || hclen < 0) return false;
                hlit += 257;
                hdist += 1;
                hclen += 4;
                if (hlit > 286 || hdist > 30) return false;

                uint8_t clen[19];
                memset(clen, 0, sizeof(clen));
                for (int i = 0; i < hclen; i++) {
                    int v = br_read_bits(&br, 3);
                    if (v < 0) return false;
                    clen[clen_order[i]] = (uint8_t)v;
                }
                HuffTable cl_tab;
                if (!huff_build(&cl_tab, clen, 19)) return false;

                int total = hlit + hdist;
                int idx = 0;
                while (idx < total) {
                    int sym = huff_decode(&br, &cl_tab);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        lengths[idx++] = (uint8_t)sym;
                    } else if (sym == 16) {
                        if (idx == 0) return false;
                        int rep = br_read_bits(&br, 2);
                        if (rep < 0) return false;
                        rep += 3;
                        uint8_t prev = lengths[idx - 1];
                        while (rep-- > 0 && idx < total) lengths[idx++] = prev;
                    } else if (sym == 17) {
                        int rep = br_read_bits(&br, 3);
                        if (rep < 0) return false;
                        rep += 3;
                        while (rep-- > 0 && idx < total) lengths[idx++] = 0;
                    } else if (sym == 18) {
                        int rep = br_read_bits(&br, 7);
                        if (rep < 0) return false;
                        rep += 11;
                        while (rep-- > 0 && idx < total) lengths[idx++] = 0;
                    } else {
                        return false;
                    }
                }
                if (!huff_build(&lit_tab, lengths, hlit)) return false;
                if (!huff_build(&dist_tab, lengths + hlit, hdist)) return false;
            }

            for (;;) {
                int sym = huff_decode(&br, &lit_tab);
                if (sym < 0) return false;
                if (sym < 256) {
                    if (out_pos >= dst_len) return false;
                    dst[out_pos++] = (uint8_t)sym;
                } else if (sym == 256) {
                    break;
                } else {
                    int li = sym - 257;
                    if (li >= 29) return false;
                    int lex = br_read_bits(&br, len_extra[li]);
                    if (lex < 0) return false;
                    size_t length = (size_t)len_base[li] + (size_t)lex;

                    int dsym = huff_decode(&br, &dist_tab);
                    if (dsym < 0 || dsym >= 30) return false;
                    int dex = br_read_bits(&br, dist_extra[dsym]);
                    if (dex < 0) return false;
                    size_t dist = (size_t)dist_base[dsym] + (size_t)dex;
                    if (dist == 0 || dist > out_pos || out_pos + length > dst_len) return false;
                    for (size_t k = 0; k < length; k++) {
                        dst[out_pos] = dst[out_pos - dist];
                        out_pos++;
                    }
                }
            }
        } else {
            return false;
        }

        if (bfinal) break;
    }

    return out_pos == dst_len;
}
