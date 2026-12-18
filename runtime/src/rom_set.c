#include "ddragon/rom_set.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t rd16_le(const uint8_t *p) {
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32_le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

typedef struct {
    char     name[256];
    uint8_t *data;
    size_t   size;
} ZipEntry;

static void lower_str(char *dst, const char *src, size_t cap) {
    size_t i = 0;
    for (; src[i] && i + 1 < cap; i++) {
        dst[i] = (char)tolower((unsigned char)src[i]);
    }
    dst[i] = '\0';
}

static const char *base_name(const char *path) {
    const char *s1 = strrchr(path, '/');
    const char *s2 = strrchr(path, '\\');
    const char *s = s1 > s2 ? s1 : s2;
    return s ? s + 1 : path;
}

static bool append_region(DDRomRegion *r, const uint8_t *data, size_t size) {
    uint8_t *grown = (uint8_t *)realloc(r->data, r->size + size);
    if (!grown) return false;
    memcpy(grown + r->size, data, size);
    r->data = grown;
    r->size += size;
    r->file_count++;
    return true;
}

/* Sort helper so ROM chips in a region concatenate in canonical MAME order */
static int cmp_entry_name(const void *a, const void *b) {
    const ZipEntry *ea = (const ZipEntry *)a;
    const ZipEntry *eb = (const ZipEntry *)b;
    char la[256], lb[256];
    lower_str(la, base_name(ea->name), sizeof(la));
    lower_str(lb, base_name(eb->name), sizeof(lb));
    return strcmp(la, lb);
}

static bool starts_with(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}

static bool match_chip(const char *lower_name, char id) {
    /* Matches MAME Double Dragon names like:
     *   21j-1, 21j-1.26, 21j-1-5.26, 21a-1, 21j-a, etc.
     */
    if (strlen(lower_name) >= 5 &&
        lower_name[0] == '2' && lower_name[1] == '1' &&
        (lower_name[2] == 'j' || lower_name[2] == 'a' || lower_name[2] == 'b') &&
        lower_name[3] == '-' && lower_name[4] == id) {
        return true;
    }
    return false;
}

static bool load_zip_entries(const char *zip_path, ZipEntry **out_entries, size_t *out_count,
                             char *err, size_t err_cap) {
    FILE *f = fopen(zip_path, "rb");
    if (!f) {
        snprintf(err, err_cap, "No se pudo abrir %s", zip_path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long fsize_l = ftell(f);
    if (fsize_l < 22) {
        fclose(f);
        snprintf(err, err_cap, "Archivo ZIP demasiado chico o invalido: %s", zip_path);
        return false;
    }
    size_t fsize = (size_t)fsize_l;
    fseek(f, 0, SEEK_SET);

    uint8_t *buf = (uint8_t *)malloc(fsize);
    if (!buf || fread(buf, 1, fsize, f) != fsize) {
        free(buf);
        fclose(f);
        snprintf(err, err_cap, "Error leyendo %s", zip_path);
        return false;
    }
    fclose(f);

    /* Find End of Central Directory (0x06054b50) */
    size_t eocd = SIZE_MAX;
    size_t min_pos = fsize > 65557 ? fsize - 65557 : 0;
    for (size_t pos = fsize - 22; ; pos--) {
        if (rd32_le(buf + pos) == 0x06054b50u) {
            eocd = pos;
            break;
        }
        if (pos == min_pos) break;
    }
    if (eocd == SIZE_MAX) {
        free(buf);
        snprintf(err, err_cap, "No se encontro cabecera ZIP (EOCD) en %s", zip_path);
        return false;
    }

    uint16_t num_entries = rd16_le(buf + eocd + 10);
    uint32_t cd_offset = rd32_le(buf + eocd + 16);
    if (cd_offset >= fsize) {
        free(buf);
        snprintf(err, err_cap, "Directorio central ZIP invalido en %s", zip_path);
        return false;
    }

    ZipEntry *entries = (ZipEntry *)calloc(num_entries ? num_entries : 1, sizeof(ZipEntry));
    if (!entries) {
        free(buf);
        snprintf(err, err_cap, "Sin memoria al leer ZIP");
        return false;
    }

    size_t cd_pos = cd_offset;
    size_t count = 0;
    for (uint16_t i = 0; i < num_entries; i++) {
        if (cd_pos + 46 > fsize || rd32_le(buf + cd_pos) != 0x02014b50u) break;
        uint16_t method = rd16_le(buf + cd_pos + 10);
        uint32_t comp_size = rd32_le(buf + cd_pos + 20);
        uint32_t uncomp_size = rd32_le(buf + cd_pos + 24);
        uint16_t name_len = rd16_le(buf + cd_pos + 28);
        uint16_t extra_len = rd16_le(buf + cd_pos + 30);
        uint16_t comment_len = rd16_le(buf + cd_pos + 32);
        uint32_t local_off = rd32_le(buf + cd_pos + 42);

        if (cd_pos + 46 + name_len > fsize) break;
        size_t copy_len = name_len < sizeof(entries[count].name) - 1 ? name_len : sizeof(entries[count].name) - 1;
        memcpy(entries[count].name, buf + cd_pos + 46, copy_len);
        entries[count].name[copy_len] = '\0';

        cd_pos += 46 + name_len + extra_len + comment_len;

        if (uncomp_size == 0 || local_off + 30 > fsize || rd32_le(buf + local_off) != 0x04034b50u) {
            continue;
        }
        uint16_t l_name_len = rd16_le(buf + local_off + 26);
        uint16_t l_extra_len = rd16_le(buf + local_off + 28);
        size_t data_off = (size_t)local_off + 30 + l_name_len + l_extra_len;
        if (data_off + comp_size > fsize) continue;

        uint8_t *out_data = (uint8_t *)malloc(uncomp_size);
        if (!out_data) continue;

        bool ok = false;
        if (method == 0 && comp_size == uncomp_size) {
            memcpy(out_data, buf + data_off, uncomp_size);
            ok = true;
        } else if (method == 8) {
            ok = dd_inflate_raw(buf + data_off, comp_size, out_data, uncomp_size);
        }

        if (ok) {
            entries[count].data = out_data;
            entries[count].size = uncomp_size;
            count++;
        } else {
            free(out_data);
        }
    }

    free(buf);
    *out_entries = entries;
    *out_count = count;
    return true;
}

bool dd_romset_load(DDRomSet *rom, const char *path, char *err, size_t err_cap) {
    memset(rom, 0, sizeof(*rom));
    snprintf(rom->source_path, sizeof(rom->source_path), "%s", path);

    ZipEntry *entries = NULL;
    size_t count = 0;
    if (!load_zip_entries(path, &entries, &count, err, err_cap)) {
        return false;
    }
    if (count == 0) {
        free(entries);
        snprintf(err, err_cap, "El ZIP %s no contiene archivos descomprimibles", path);
        return false;
    }

    qsort(entries, count, sizeof(ZipEntry), cmp_entry_name);

    /* Assign chips to Double Dragon (MAME ddragon) regions:
     *   21j-0*: soundcpu (32 KB)
     *   21j-1*: maincpu fixed 0x8000-0xFFFF (32 KB)
     *   21j-2*, 21j-3*, 21j-4*: maincpu banked 0x4000-0x7FFF (32 KB each -> 16 KB banks)
     *   21j-5*: chars (32 KB, 8x8 4bpp)
     *   21j-6*: adpcm1 (64 KB)
     *   21j-7*: adpcm2 (64 KB)
     *   21j-8*, 21j-9*, 21j-j*: tiles (16x16 4bpp)
     *   21j-a* .. 21j-h*: sprites (16x16 4bpp)
     *   21j-k*: priority PROM (256 B)
     *   *63701* / *mcu* / *sub*: subcpu HD63701
     */
    for (size_t i = 0; i < count; i++) {
        char lname[256];
        lower_str(lname, base_name(entries[i].name), sizeof(lname));

        if (match_chip(lname, '0')) {
            append_region(&rom->sound_cpu, entries[i].data, entries[i].size);
        } else if (match_chip(lname, '1')) {
            append_region(&rom->main_fixed, entries[i].data, entries[i].size);
        } else if (match_chip(lname, '2') || match_chip(lname, '3') || match_chip(lname, '4')) {
            append_region(&rom->main_banked, entries[i].data, entries[i].size);
        } else if (match_chip(lname, '5')) {
            append_region(&rom->chars, entries[i].data, entries[i].size);
        } else if (match_chip(lname, '6')) {
            append_region(&rom->adpcm1, entries[i].data, entries[i].size);
        } else if (match_chip(lname, '7')) {
            append_region(&rom->adpcm2, entries[i].data, entries[i].size);
        } else if (match_chip(lname, '8') || match_chip(lname, '9') ||
                   match_chip(lname, 'i') || match_chip(lname, 'j')) {
            append_region(&rom->tiles, entries[i].data, entries[i].size);
        } else if (match_chip(lname, 'a') || match_chip(lname, 'b') || match_chip(lname, 'c') ||
                   match_chip(lname, 'd') || match_chip(lname, 'e') || match_chip(lname, 'f') ||
                   match_chip(lname, 'g') || match_chip(lname, 'h')) {
            append_region(&rom->sprites, entries[i].data, entries[i].size);
        } else if (match_chip(lname, 'k')) {
            append_region(&rom->proms, entries[i].data, entries[i].size);
        } else if (strstr(lname, "63701") || strstr(lname, "mcu") || starts_with(lname, "sub")) {
            append_region(&rom->sub_cpu, entries[i].data, entries[i].size);
        }

        free(entries[i].data);
    }
    free(entries);

    if (rom->main_fixed.size == 0 && rom->chars.size == 0 && rom->sprites.size == 0) {
        dd_romset_free(rom);
        snprintf(err, err_cap,
                 "No se encontraron ROMs de Double Dragon (21j-*) dentro de %s", path);
        return false;
    }
    return true;
}

void dd_romset_free(DDRomSet *rom) {
    free(rom->main_fixed.data);
    free(rom->main_banked.data);
    free(rom->sub_cpu.data);
    free(rom->sound_cpu.data);
    free(rom->chars.data);
    free(rom->tiles.data);
    free(rom->sprites.data);
    free(rom->adpcm1.data);
    free(rom->adpcm2.data);
    free(rom->proms.data);
    memset(rom, 0, sizeof(*rom));
}
