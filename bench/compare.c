/* SPDX-License-Identifier: GPL-2.0-only
 * Differential libretro verification. This process is never timed and never
 * persists emulated data. The two builds must share the public source ABI. */
#include <dlfcn.h>
#include <stddef.h>
#include <time.h>
#include <libretro.h>
#include "shared.h"
#include "inputs.h"

#define REQUIRE(expr) do { if (!(expr)) { \
    fprintf(stderr, "frame %u, line %d: %s\n", frame, __LINE__, #expr); exit(1); \
} } while (0)

typedef struct {
    void *handle;
    __typeof__(&retro_run) run;
    __typeof__(&retro_serialize) save;
    __typeof__(&retro_unserialize) load;
    unsigned char *ram, *sram, *state;
    size_t size;
    const void *video, *audio;
    int32_t *carry;
    int32_t (*irq)(int32_t);
} Machine;

static Machine machine[2], *active;
static unsigned frame, keys;

static void *symbol(Machine *m, const char *name)
{
    void *address = dlsym(m->handle, name);
    if (!address) {
        fprintf(stderr, "%s\n", dlerror());
        exit(1);
    }
    return address;
}

#define API(m, name) ((__typeof__(&retro_##name))symbol(m, "retro_" #name))

static void logger(enum retro_log_level level, const char *fmt, ...) {}

static bool environment(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback *)data)->log = logger;
        return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *(const char **)data = "/dev/null"; /* No optional BIOS. */
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        REQUIRE(*(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565);
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *v = data;
        v->value = (!strcmp(v->key, "smsplus_hardware") ||
                    !strcmp(v->key, "smsplus_region") ||
                    !strcmp(v->key, "smsplus_fm_sound")) ? "auto" : "disabled";
        return true;
    }
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *(bool *)data = true;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = false;
        return true;
    default:
        return false;
    }
}

static void video(const void *pixels, unsigned width, unsigned height, size_t pitch)
{
    REQUIRE(pixels && width == 256 && height == 192 && pitch == 512);
    active->video = pixels;
}

static size_t audio(const int16_t *samples, size_t count)
{
    REQUIRE(samples && count == 735);
    active->audio = samples;
    return count;
}

static void poll(void) {}

static int16_t input_state(unsigned port, unsigned device, unsigned index, unsigned id)
{
    if (port || device != RETRO_DEVICE_JOYPAD) return 0;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return keys;
    return id < 16 && (keys & (1u << id));
}

static void start(Machine *m, const char *path, const struct retro_game_info *game)
{
    active = m;
    m->handle = dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_FIRST);
    if (!m->handle) {
        fprintf(stderr, "%s\n", dlerror());
        exit(1);
    }
    REQUIRE(API(m, api_version)() == RETRO_API_VERSION);
    struct retro_system_info info;
    API(m, get_system_info)(&info);
    REQUIRE(!strcmp(info.library_name, "SMS Plus GX"));
    API(m, set_environment)(environment);
    API(m, set_video_refresh)(video);
    API(m, set_audio_sample_batch)(audio);
    API(m, set_input_poll)(poll);
    API(m, set_input_state)(input_state);
    API(m, init)();
    REQUIRE(API(m, load_game)(game));
    struct retro_system_av_info av;
    API(m, get_system_av_info)(&av);
    REQUIRE(av.timing.fps == 60 && av.timing.sample_rate == 44100);
    REQUIRE(API(m, get_memory_size)(RETRO_MEMORY_SYSTEM_RAM) == 8192);
    REQUIRE(API(m, get_memory_size)(RETRO_MEMORY_SAVE_RAM) == 32768);
    m->ram = API(m, get_memory_data)(RETRO_MEMORY_SYSTEM_RAM);
    m->sram = API(m, get_memory_data)(RETRO_MEMORY_SAVE_RAM);
    m->size = API(m, serialize_size)();
    uint32_t (*ym_size)(void) = symbol(m, "YM2413_GetContextSize");
    uint32_t (*fm_size)(void) = symbol(m, "FM_GetContextSize");
    size_t expected = sizeof(vdp_t) + sizeof(sms_t) + 4 + 32768 + sizeof(z80_t)
                    + ym_size() + fm_size() + sizeof(sn76489_t);
    REQUIRE(m->ram && m->sram && m->size == expected);
    m->state = malloc(m->size);
    REQUIRE(m->state);
    m->run = API(m, run);
    m->save = API(m, serialize);
    m->load = API(m, unserialize);
    m->carry = symbol(m, "z80_cycle_count");
    m->irq = symbol(m, "sms_irq_callback");
}

static void finish(Machine *m)
{
    active = m;
    API(m, unload_game)();
    API(m, deinit)();
    dlclose(m->handle);
    free(m->state);
}

static void equal(const char *what, const void *a, const void *b, size_t size)
{
    if (!memcmp(a, b, size)) return;
    const uint8_t *x = a, *y = b;
    size_t i = 0;
    while (i < size && x[i] == y[i]) ++i;
    fprintf(stderr, "frame %u: %s differs at byte %zu\n", frame, what, i);
    exit(1);
}

static void compare_state(void)
{
    Machine *a = machine, *b = machine + 1;
    /* The serializer includes a native callback address. Check it against
     * the symbol of its own library, then compare every other byte. */
    const size_t irq = sizeof(vdp_t) + sizeof(sms_t) + 4 + 32768 +
                       offsetof(z80_t, irq_callback);
    for (unsigned i = 0; i < 2; i++) {
        Machine *m = &machine[i];
        REQUIRE(m->save(m->state, m->size));
        equal("irq_callback", m->state + irq, &m->irq, sizeof(m->irq));
    }
    size_t tail = irq + sizeof(a->irq);
    equal("VDP, SMS, SRAM, Z80", a->state, b->state, irq);
    equal("Z80, FM, PSG", a->state + tail, b->state + tail, a->size - tail);
    REQUIRE(*a->carry == *b->carry);
}

static void check_one(void)
{
    Machine *a = machine, *b = machine + 1;
    for (unsigned i = 0; i < 2; ++i) {
        active = &machine[i];
        active->video = active->audio = NULL;
        active->run();
        REQUIRE(active->video && active->audio);
    }
    ++frame;
    equal("RGB565", a->video, b->video, 256 * 192 * 2);
    equal("PCM", a->audio, b->audio, 735 * 4);
    compare_state();
}

static void reload_states(int swap)
{
    compare_state();
    for (unsigned i = 0; i < 2; ++i) {
        active = &machine[i];
        REQUIRE(active->load(machine[swap ? 1 - i : i].state, active->size));
    }
    compare_state();
}

/* Short isolated fixtures in the test process. Exercise the optimizations
 * even when the game's usual control path does not visit a corner case. */
#define FN(m, name) ((__typeof__(&name))symbol(m, #name))

static void audio_edges(void)
{
    snd_t *mix[2];
    for (unsigned k = 0; k < 2; ++k) {
        mix[k] = symbol(machine + k, "snd");
        REQUIRE(((sms_t *)symbol(machine + k, "sms"))->use_fm);
    }
    int fm_played = 0, stereo_played = 0;
    for (unsigned pass = 0; pass < 32; ++pass) {
        for (unsigned k = 0; k < 2; ++k) {
            Machine *m = machine + k;
            __typeof__(&psg_write) psg = FN(m, psg_write);
            __typeof__(&psg_stereo_w) stereo = FN(m, psg_stereo_w);
            __typeof__(&fmunit_write) fm = FN(m, fmunit_write);
            __typeof__(&SMSPLUS_sound_update) update = FN(m, SMSPLUS_sound_update);
            for (int line = 0; line < 262; ++line) {
                if (line == 0 || line == 1 || line == 260 || line == 261 || line % 29 == 7) {
                    psg(0x80 | ((pass + line) & 15));
                    psg((line / 3 + pass) & 63);
                    psg(0x90 | (pass & 15));
                    psg(0xe0 | (line & 7));
                    psg(0xf3);
                    stereo((line & 1) ? 0xff : 0x81);
                }
                if (pass && line == 97) {
                    fm(0, 0x30); fm(1, 0x10);
                    fm(0, 0x10); fm(1, 0x9a + pass);
                    fm(0, 0x20); fm(1, (pass & 4) ? 0x08 : 0x18);
                    fm(0, 0x0e); fm(1, pass & 8 ? 0x3f : 0);
                }
                update(line);
            }
        }
        equal("audio writes near scanline boundaries", mix[0]->output, mix[1]->output, 735 * 4);
        for (int j = 0; j < 735; ++j) {
            fm_played |= mix[0]->stream[STREAM_FM_MO][j] != 0;
            stereo_played |= mix[0]->output[2*j] != mix[0]->output[2*j+1];
        }
        compare_state();
    }
    REQUIRE(fm_played && stereo_played);
    fprintf(stderr, "32 audio frames OK: PSG, stereo, FM, rhythm and scanline writes\n");
}

static void video_edges(void)
{
    vdp_t *v[2];
    bitmap_t *out[2];
    void (*draw[2])(int32_t);
    for (int k = 0; k < 2; ++k) {
        Machine *m = machine + k;
        v[k] = symbol(m, "vdp");
        out[k] = symbol(m, "bitmap");
        draw[k] = FN(m, render_line);
        REQUIRE(out[k]->pitch == 512 && out[k]->viewport.h == 192);
        REQUIRE(*FN(m, render_bg) == FN(m, render_bg_sms));
        REQUIRE(*FN(m, render_obj) == FN(m, render_obj_sms));
        v[k]->ntab = 0x3800;
        v[k]->satb = 0x3f00;
        v[k]->mode = 8;
        for (int i = 0; i < 32; ++i) {
            v[k]->cram[i] = (i * 13) & 63;
            FN(m, palette_sync)(i);
        }
    }
    for (int test = 0; test < 128; ++test) {
        for (int k = 0; k < 2; ++k) {
            Machine *m = machine + k;
            unsigned seed = test + 43;
            for (size_t i = 0; i < sizeof(v[k]->vram); ++i) {
                seed = 1664525u * seed + 1013904223u;
                v[k]->vram[i] = seed >> 24;
            }
            v[k]->reg[0] = 4 | ((test & 0x18) << 3) | (test & 0x20);
            v[k]->reg[1] = 0x40 | ((test >> 5) & 3);
            v[k]->reg[8] = (test * 29) & 255;
            v[k]->vscroll = (test * 67) & 255;
            v[k]->status = v[k]->spr_ovr = 0;
            v[k]->extended = test % 3;
            v[k]->height = v[k]->extended == 2 ? 240 : v[k]->extended ? 224 : 192;
            uint8_t *sat = v[k]->vram + v[k]->satb;
            if (test & 1) memset(sat, 242, 18);
            if (test % 4 != 0) sat[(test * 5) & 63] = 208;
            *FN(m, bg_list_index) = 512;
            memset(symbol(m, "bg_name_dirty"), 0xff, 512);
            uint16_t *names = symbol(m, "bg_name_list");
            for (int i = 0; i < 512; ++i) names[i] = i;
        }
        for (int line = 0; line < 262; ++line) {
            for (int k = 0; k < 2; ++k) {
                v[k]->line = line;
                draw[k](line);
            }
            REQUIRE(v[0]->status == v[1]->status && v[0]->spr_ovr == v[1]->spr_ovr);
            REQUIRE(v[0]->spr_col == v[1]->spr_col);
        }
        equal("scroll and sprites", out[0]->data, out[1]->data, 192 * 512);
    }
    fprintf(stderr, "128 VDP frames OK: scroll, clipping, zoom, overflow and collisions\n");
}

/* Use synthetic, side-effect-free memory for the Z80, never the ROM buffer. */
static void z80_edges(void)
{
    static uint8_t memory[65536];
    uint8_t *page[2][64];
    z80_t *cpu[2];
    int32_t (*run[2])(int32_t);
    for (int k = 0; k < 2; ++k) {
        Machine *m = machine + k;
        cpu[k] = symbol(m, "Z80");
        run[k] = FN(m, z80_execute);
        uint8_t **map = symbol(m, "cpu_readmap");
        memcpy(page[k], map, sizeof(page[k]));
        for (int i = 0; i < 64; ++i) map[i] = memory + 1024 * i;
    }
    static const unsigned address[] = {0x100, 0x3fb, 0x3fd, 0x3ff, 0xfffa, 0xfffd, 0xffff};
    unsigned tests = 0;
    for (size_t a = 0; a < sizeof(address) / sizeof(*address); ++a) {
        for (int kind = 0; kind < 9; ++kind) {
            memset(memory, 0x76, sizeof(memory)); /* HALT outside the fixture */
            unsigned pc = address[a];
            uint8_t ops[] = {0x3a, 0xf0, 0xcc, 0xb7, 0x20, 0xfa};
            if (kind == 4) ops[3] = 0xaf; /* XOR A */
            if (kind == 5) ops[4] = 0x28; /* JR Z */
            if (kind == 6) ops[5] = 0x00; /* different displacement */
            for (unsigned i = 0; i < sizeof(ops); ++i)
                memory[(pc + i) & 0xffff] = ops[i];
            if (kind == 7) memory[(pc - 1) & 0xffff] = 0xdd;
            memory[0xccf0] = kind == 0 ? 0 : kind == 1 ? 1 : kind == 2 ? 0x80 : 255;
            for (int cycles = 1; cycles <= 512; ++cycles) {
                z80_t result[2];
                int spent[2];
                for (int k = 0; k < 2; ++k) {
                    z80_t *z = cpu[k];
                    memset(z, 0, sizeof(*z));
                    z->irq_callback = machine[k].irq;
                    z->pc.w.l = (uint16_t)(pc - (kind == 7));
                    z->sp.w.l = 0xd800;
                    z->af.w.l = 0xba3f;
                    z->r = (uint8_t)(cycles * 7);
                    z->iff1 = 1;
                    z->after_ei = z->irq_state = (kind == 8);
                    *machine[k].carry = 0;
                    spent[k] = run[k](cycles);
                    result[k] = *z;
                    result[k].irq_callback = NULL;
                }
                REQUIRE(spent[0] == spent[1]);
                equal("Z80 instruction boundary", result, result+1, sizeof(result[0]));
                ++tests;
            }
        }
    }
    for (int k = 0; k < 2; ++k)
        memcpy(symbol(machine+k, "cpu_readmap"), page[k], sizeof(page[k]));
    fprintf(stderr, "%u Z80 slices OK: cycle boundaries, wraparound, flags and IRQ after EI\n", tests);
}

static void game_check(int balloon, int reload)
{
    static uint16_t prev[256*192];
    unsigned changed = 0, non_silent = 0, modes[256] = {0};
    while (frame < TOTAL) {
        if (reload && frame == ROUTE_FRAMES)
            reload_states(0);
        keys = controle(frame, balloon);
        check_one();
        if (!balloon && frame == 1259) REQUIRE(machine[0].ram[0x202] == 9);
        if (!balloon && frame == 2537) REQUIRE(machine[0].ram[0x202] == 13);
        if (frame > ROUTE_FRAMES) {
            if (!balloon) ++modes[machine[0].ram[0x202]];
            if (memcmp(prev, machine[0].video, sizeof(prev))) ++changed;
            const int16_t *pcm = machine[0].audio;
            for (unsigned i = 0; i < 1470; ++i)
                if (pcm[i]) { ++non_silent; break; }
        }
        if (frame >= ROUTE_FRAMES) memcpy(prev, machine[0].video, sizeof(prev));
    }
    unsigned verified = frame;
    reload_states(1);
    for (unsigned i = 0; i < 120; ++i) {
        keys = controle(frame, balloon);
        check_one();
    }
    /* The audio fixture requires FM. Check that the game has it enabled in
     * both libraries before exercising its registers. */
    int fm = ((sms_t *)symbol(machine, "sms"))->use_fm;
    REQUIRE(fm == ((sms_t *)symbol(machine + 1, "sms"))->use_fm);
    if (fm) audio_edges();
    video_edges();
    z80_edges();
    if (reload)
        printf("{\"reload_at\":%u,\"verified_frames\":%u,", ROUTE_FRAMES, verified);
    else
        printf("{\"continuous_frames\":%u,", verified);
    printf("\"state_bytes\":%zu,\"extended_changes\":%u,"
           "\"extended_non_silent\":%u,\"cross_load_frames\":%u,\"audio_fixtures\":%u,"
           "\"video_fixtures\":128,\"z80_fixtures\":32256,\"extended_ram_202\":{",
           machine[0].size, changed, non_silent, frame - verified, fm ? 32u : 0u);
    int printed = 0;
    for (int i = 0; i < 256; ++i)
        if (modes[i]) printf("%s\"%d\":%u", printed++ ? "," : "", i, modes[i]);
    puts("}}");
}

static void vdp_suite(void)
{
    static const char *headers[] = {"SMS VDP data test", "SMS VDP misc test", "SMS VDP sprite test"};
    static const unsigned start[] = {1, 21, 41}, stop[] = {19, 36, 60};
    vdp_t *video_state = symbol(machine, "vdp");
    unsigned successes = 0;
    for (unsigned page = 0; page < 3; ++page) {
        for (unsigned i = 0; i < 1200; ++i) {
            keys = (i >= 720 && i < 724) ? PAD(B) : 0;
            check_one();
        }
        char lines[24][33];
        for (unsigned y = 0; y < 24; ++y) {
            for (unsigned x = 0; x < 32; ++x) {
                unsigned tile = video_state->vram[0x3800 + 64 * y + 2 * x];
                lines[y][x] = tile < 95 ? (char)(32 + tile) : '?';
            }
            lines[y][32] = 0;
        }
        REQUIRE(strstr(lines[0], headers[page]));
        unsigned passed = 0;
        for (unsigned n = start[page]; n <= stop[page]; ++n) {
            const char *line = lines[2 + n - start[page]];
            unsigned value = machine[0].ram[0x900 + n - 1];
            int ok = (n == 21) ? value == 2 : value == 0;
            REQUIRE(strstr(line, ok ? "Ok." : "Error."));
            if (n == 21) REQUIRE(strstr(line, "NTSC"));
            REQUIRE(ok);
            passed += ok;
        }
        successes += passed;
    }
    REQUIRE(successes == 55);
    printf("{\"frames\":%u,\"passed\":%u}\n", frame, successes);
}

static void z80_suite(void)
{
    /* Both cartridges output a text report to the first 16 KiB of emulated SRAM.
     * Compare all video/audio/state bytes on every frame. No button presses. */
    while (frame < 4000000) {
        check_one();
        if (frame % 600) continue;
        char report[16385];
        memcpy(report, machine[0].sram, sizeof(report) - 1);
        size_t len = sizeof(report) - 1;
        while (len && (report[len-1] == ' ' || report[len-1] == 0)) --len;
        report[len] = 0;
        REQUIRE(strstr(report, "Z80 Instruction Exerciser"));
        if (strstr(report, "Tests complete")) {
            unsigned ok = 0;
            for (const char *p = report; (p = strstr(p, " OK")); p += 3)
                if (p[3] == '\r' || p[3] == '\n') ++ok;
            REQUIRE(ok == 79 && !strstr(report, " expected "));
            printf("{\"frames\":%u,\"passed\":%u}\n", frame, ok);
            return;
        }
    }
    REQUIRE(0 && "Z80 test timed out");
}

int main(int argc, char **argv)
{
    REQUIRE(argc == 5 || (argc == 6 && !strcmp(argv[5], "--reload")));
    int vdp_test = !strcmp(argv[4], "vdp");
    int zex = !strcmp(argv[4], "zexall") || !strcmp(argv[4], "zexdoc");
    int balloon = !strcmp(argv[4], "balloon");
    REQUIRE(vdp_test || zex || balloon || !strcmp(argv[4], "br") || !strcmp(argv[4], "mod"));
    FILE *f = fopen(argv[3], "rb");
    REQUIRE(f);
    size_t size = vdp_test ? 32768 : zex ? 65536 : balloon ? 262144 : 524288;
    uint8_t *rom = malloc(size);
    REQUIRE(rom && fread(rom, 1, size, f) == size && fgetc(f) == EOF);
    fclose(f);
    struct retro_game_info game = {argv[3], rom, size, NULL};
    start(machine, argv[1], &game);
    start(machine + 1, argv[2], &game);
    REQUIRE(machine[0].handle != machine[1].handle);
    if (vdp_test) vdp_suite();
    else if (zex) z80_suite();
    else game_check(balloon, argc == 6);
    finish(machine + 1);
    finish(machine);
    free(rom);
    return 0;
}
