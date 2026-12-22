/* SPDX-License-Identifier: GPL-2.0-only */
/* Independent, synchronous time measurement using only the public libretro API.
 * A process loads one library. All inputs are prepared outside the timed region. */
#include <dlfcn.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <libretro.h>
#include "inputs.h"

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
static uint16_t pads[TOTAL], keys;
static unsigned videos, batches;

static void logger(enum retro_log_level level, const char *fmt, ...) {}
static bool env(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback *)data)->log = logger;
        return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
        *(const char **)data = "/dev/null";
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        CHECK(*(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565);
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *v = data;
        v->value = (!strcmp(v->key, "smsplus_hardware") || !strcmp(v->key, "smsplus_region")
                    || !strcmp(v->key, "smsplus_fm_sound")) ? "auto" : "disabled";
        return true;
    }
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
    default: return false;
    }
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
    CHECK(data && w == 256 && h == 192 && pitch == 512);
    ++videos;
}
static size_t audio(const int16_t *data, size_t n)
{
    CHECK(data && n == 735);
    ++batches;
    return n;
}
static void poll(void) {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
    if (port || device != RETRO_DEVICE_JOYPAD) return 0;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return keys;
    return id < 16 && (keys & (1u << id));
}
static uint64_t ns(clockid_t id)
{
    struct timespec t;
    CHECK(clock_gettime(id, &t) == 0);
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}
static void *sym(void *lib, const char *name)
{
    void *p = dlsym(lib, name);
    CHECK(p);
    return p;
}
#define CORE(x) ((__typeof__(&retro_##x))sym(lib, "retro_" #x))
int main(int argc, char **argv)
{
    CHECK(argc == 5 || (argc == 6 && !strcmp(argv[5], "--reload")));
    int balloon = !strcmp(argv[3], "balloon");
    unsigned end = !strcmp(argv[4], "short") ? ROUTE_FRAMES : TOTAL;
    int trace = !strcmp(argv[4], "trace");
    for (unsigned f = 0; f < end; ++f) pads[f] = controle(f, balloon);
    size_t size = balloon ? 262144 : 524288;
    uint8_t *rom = malloc(size);
    FILE *file = fopen(argv[2], "rb");
    CHECK(file && rom && fread(rom, 1, size, file) == size && fgetc(file) == EOF);
    fclose(file);
    void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL | RTLD_FIRST);
    CHECK(lib && CORE(api_version)() == RETRO_API_VERSION);
    struct retro_game_info game = {argv[2], rom, size, NULL};
    CORE(set_environment)(env);
    CORE(set_video_refresh)(video);
    CORE(set_audio_sample_batch)(audio);
    CORE(set_input_poll)(poll);
    CORE(set_input_state)(input);
    CORE(init)();
    CHECK(CORE(load_game)(&game));
    struct retro_system_av_info av;
    CORE(get_system_av_info)(&av);
    CHECK(av.timing.fps == 60 && av.timing.sample_rate == 44100);
    __typeof__(&retro_run) run = CORE(run);
    static uint64_t dt[TOTAL], cpu[2], wall[2];
    for (unsigned i = 0, start = 0; start < end; ++i) {
        unsigned stop = i ? end : ROUTE_FRAMES;
        /* Optional same-core round trip, entirely outside the timed sections.
         * State restoration can activate the otherwise unused FM unit. */
        if (i && argc == 6) {
            size_t size = CORE(serialize_size)();
            void *state = malloc(size);
            CHECK(size && state && CORE(serialize)(state, size));
            CHECK(CORE(unserialize)(state, size));
            free(state);
        }
        uint64_t a = ns(CLOCK_MONOTONIC), b = ns(CLOCK_PROCESS_CPUTIME_ID);
        if (trace) {
            for (unsigned f = start; f < stop; ++f) {
                keys = pads[f];
                uint64_t t = ns(CLOCK_MONOTONIC);
                run();
                dt[f] = ns(CLOCK_MONOTONIC) - t;
            }
        } else {
            for (unsigned f = start; f < stop; ++f) {
                keys = pads[f];
                run();
            }
        }
        cpu[i] = ns(CLOCK_PROCESS_CPUTIME_ID) - b;
        wall[i] = ns(CLOCK_MONOTONIC) - a;
        CHECK(videos == stop && batches == stop);
        start = stop;
    }
    if (trace) {
        CHECK(fwrite(dt, sizeof(*dt), end, stdout) == end);
    } else {
        printf("{\"short\":[%" PRIu64 ",%" PRIu64 "]", cpu[0], wall[0]);
        if (end == TOTAL) printf(",\"extended\":[%" PRIu64 ",%" PRIu64 "]", cpu[1], wall[1]);
        puts("}");
    }
    CORE(unload_game)();
    CORE(deinit)();
    dlclose(lib);
    free(rom);
    return 0;
}
