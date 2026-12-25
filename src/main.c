#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <time.h>
#include <libgen.h>
#include "config.h"
#include "overlay.h"
#include "c128.h"
#include "paste.h"
#include "monitor.h"
#include "videocap.h"
#include "notify.h"
#include "snapshot.h"
#include "leds.h"
#include "compat_win.h"
#include "startup_debug.h"
#include "shutter_wav.h"
#include "frame_pacer.h"

/* notify.c forward-declares this debug master switch (defined in the
 * machine file in the reference tree); provide it here so the module links. */
int g_debug_enabled = 0;

/* Boot-progress trace enabled with C128_BOOT_TRACE=1. */
static bool g_boot_trace = false;
static bool g_sid_trace = false;

static bool iec_c64_mode(void *ctx) {
    return c128_is_c64_mode((const C128 *)ctx);
}

/* One-shot PPM capture (C128_SAVE_PPM=<path>) for visual debugging. */
static char *g_save_ppm = NULL;
static int   g_save_ppm_frame = 60;

static SDL_Gamepad *open_first_gamepad(void) {
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    SDL_Gamepad *pad = ids && count > 0 ? SDL_OpenGamepad(ids[0]) : NULL;
    SDL_free(ids);
    return pad;
}

typedef struct {
    SDL_Gamepad *pad;
    JoyAnalogGate analog;
} GamepadAxes;

static u8 poll_gamepad(GamepadAxes *axes, SDL_Gamepad *pad) {
    if (!pad) return 0;
    if (axes->pad != pad) {
        axes->pad = pad;
        joyports_analog_gate_reset(&axes->analog);
    }
    u8 pressed = 0;
    Sint16 x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    Sint16 y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
    /* Some controllers (notably a PS3 pad through SDL's Linux backend)
     * report -32768 for a neutral stick until the axis is first moved.  If
     * accepted immediately that holds C128 joystick UP+LEFT low, selecting
     * keyboard matrix rows 0 and 2 during every scan.  Arm each analog axis
     * only after it has visited a credible neutral position.  D-pad buttons
     * remain usable while an uninitialised analog axis is suppressed. */
    pressed |= joyports_analog_directions(&axes->analog, x, y);
    bool up = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP) ||
              (pressed & JOY_UP) != 0;
    bool down = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN) ||
                (pressed & JOY_DOWN) != 0;
    bool left = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT) ||
                (pressed & JOY_LEFT) != 0;
    bool right = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) ||
                 (pressed & JOY_RIGHT) != 0;
    pressed = 0;
    if (up != down) pressed |= up ? JOY_UP : JOY_DOWN;
    if (left != right) pressed |= left ? JOY_LEFT : JOY_RIGHT;
    if (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH) ||
        SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST)) pressed |= JOY_FIRE;
    return pressed;
}

static void release_mouse(SDL_Window **captured, JoyPorts *ports) {
    if (*captured) SDL_SetWindowRelativeMouseMode(*captured, false);
    *captured = NULL;
    for (unsigned port = 0; port < 2; ++port) {
        joyports_mouse_button(ports, port, false, false);
        joyports_mouse_button(ports, port, true, false);
    }
}

/* --- Dual-display video capture state (F6). --- */
static VideoCapture g_videocap;

static bool start_video_capture(const char *path, int gif_width, int gif_fps,
                                bool unified) {
    if (!videocap_start(&g_videocap, path, gif_width, gif_fps, unified)) {
        fprintf(stderr, "[videocap] could not open VIC/VDC GIF output for '%s'\n",
                path ? path : "");
        notify_post("COULD NOT START VIC/VDC GIF RECORDING");
        return false;
    }
    if (unified) {
        fprintf(stderr, "[videocap] unified VIC+VDC recording to %s\n",
                videocap_unified_path(&g_videocap));
        notify_post("RECORDING UNIFIED VIC + VDC GIF");
    } else {
        fprintf(stderr, "[videocap] VIC recording to %s\n",
                videocap_vic_path(&g_videocap));
        fprintf(stderr, "[videocap] VDC recording to %s\n",
                videocap_vdc_path(&g_videocap));
        notify_post("RECORDING VIC + VDC GIFS");
    }
    return true;
}

static void stop_video_capture(void) {
    if (!videocap_active(&g_videocap)) return;
    int vic_frames = 0, vdc_frames = 0, unified_frames = 0;
    const char *vic_path = videocap_vic_path(&g_videocap);
    const char *vdc_path = videocap_vdc_path(&g_videocap);
    const char *unified_path = videocap_unified_path(&g_videocap);
    bool unified = unified_path[0] != '\0';
    videocap_stop(&g_videocap, &vic_frames, &vdc_frames, &unified_frames);
    if (unified) {
        fprintf(stderr, "[videocap] unified GIF stopped (%d frames): %s\n",
                unified_frames, unified_path);
        notify_post("UNIFIED VIC + VDC GIF SAVED");
    } else {
        fprintf(stderr, "[videocap] VIC GIF stopped (%d frames): %s\n",
                vic_frames, vic_path);
        fprintf(stderr, "[videocap] VDC GIF stopped (%d frames): %s\n",
                vdc_frames, vdc_path);
        notify_post("VIC + VDC GIFS SAVED");
    }
}

static void usage(const char *argv0) {
    fprintf(stderr,
        "1986 — Commodore C128DCR emulator (scaffolding)\n"
        "Usage: %s [options]\n"
        "  --scale N        window scale (1..4, default 2)\n"
        "  --fullscreen     start fullscreen\n"
        "  --fast           run the 8502 at 2 MHz\n"
        "  --rom DIR        directory holding the machine ROM images\n"
        "  --disk PATH      attach a D64, D71, D81, or PRG at launch\n"
        "  --tape PATH      attach a TAP or T64 tape at launch\n"
        "  --tape-play      press Play on a mounted TAP at launch\n"
        "  --tape-play-at N press Play at emulated frame N\n"
        "  --cart PATH      attach a generic C128 CRT or raw function ROM\n"
        "  --snapshot PATH  load a 1986 C128 .vsf snapshot at launch\n"
        "  --save-snapshot PATH save a .vsf snapshot before exit\n"
        "  --gif-out PATH   start recording VIC and VDC GIF output at launch\n"
        "  --paste TEXT     inject text through the keyboard matrix\n"
        "  --paste-at N     delay --paste until emulated frame N\n"
        "  --frames N       exit after N emulated frames\n"
        "  --no-throttle    run without real-time frame pacing\n"
        "  --picotron       fit the PICOTRON/232/W card (6551 at $DE00, DB9 on a PTY)\n"
        "  --picotron-modem start the card's 6551 on the Wi-Fi modem instead of the DB9\n"
        "  --picotron-tcp N put the card's DB9 on localhost:N instead of a PTY\n"
        "  --help           this message\n"
        "\n"
        "  F1     Swap host joystick port (1/2)\n"
        "  F2     Tape Play/Stop\n"
        "  F3     Rewind tape\n"
        "  F4     Screenshot (PPM)\n"
        "  F5     Reset\n"
        "  Ctrl+F5 Power cycle (Shift+Alt+F5 also accepted)\n"
        "  F6     Toggle GIF capture\n"
        "  F7     Pause\n"
        "  F8     Monitor\n"
        "  F9     Options overlay\n"
        "  F10    Switch 40/80-column display\n"
        "  F11    Toggle fullscreen on the selected display\n"
        "  F12    Quit\n"
        "  Ctrl+V Paste clipboard text\n"
        "  Ctrl++ / Ctrl+- Adjust window scale\n",
        argv0);
}

int main(int argc, char **argv) {
    Config cfg;
    config_set_defaults(&cfg);
    const char *rom_dir = NULL;
    const char *disk_path = NULL;
    const char *tape_path = NULL;
    bool tape_autoplay = false;
    long tape_play_frame = 0;
    const char *cart_path = NULL;
    const char *gif_out = NULL;
    const char *snapshot_path = NULL;
    const char *save_snapshot_path = NULL;
    const char *paste_arg = NULL;
    long paste_frame = 0;
    long frames_arg = -1;
    bool no_throttle = false;
    bool picotron_arg = false, picotron_modem_arg = false;
    int picotron_tcp_arg = 0;
    char cfg_path[CONFIG_PATH_MAX];

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--scale") && i + 1 < argc) cfg.scale = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--fullscreen")) cfg.fullscreen = true;
        else if (!strcmp(argv[i], "--fast")) cfg.fast = true;
        else if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom_dir = argv[++i];
        else if (!strcmp(argv[i], "--disk") && i + 1 < argc) disk_path = argv[++i];
        else if (!strcmp(argv[i], "--tape") && i + 1 < argc) tape_path = argv[++i];
        else if (!strcmp(argv[i], "--tape-play")) tape_autoplay = true;
        else if (!strcmp(argv[i], "--tape-play-at") && i + 1 < argc) {
            tape_autoplay = true;
            tape_play_frame = atol(argv[++i]);
        }
        else if (!strcmp(argv[i], "--cart") && i + 1 < argc) cart_path = argv[++i];
        else if (!strcmp(argv[i], "--gif-out") && i + 1 < argc) gif_out = argv[++i];
        else if (!strcmp(argv[i], "--snapshot") && i + 1 < argc) snapshot_path = argv[++i];
        else if (!strcmp(argv[i], "--save-snapshot") && i + 1 < argc) save_snapshot_path = argv[++i];
        else if (!strcmp(argv[i], "--paste") && i + 1 < argc) paste_arg = argv[++i];
        else if (!strcmp(argv[i], "--paste-at") && i + 1 < argc) paste_frame = atol(argv[++i]);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) frames_arg = atol(argv[++i]);
        else if (!strcmp(argv[i], "--no-throttle")) no_throttle = true;
        else if (!strcmp(argv[i], "--picotron")) picotron_arg = true;
        else if (!strcmp(argv[i], "--picotron-modem")) picotron_arg = picotron_modem_arg = true;
        else if (!strcmp(argv[i], "--picotron-tcp") && i + 1 < argc) {
            picotron_arg = true;
            picotron_tcp_arg = atoi(argv[++i]);
        }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(argv[0]); return 0; }
        else if (argv[i][0] == '-') { usage(argv[0]); return 1; }
    }

    /* Load user config (overrides defaults; command-line flags above still
     * win). If there is no config file yet, create one with the defaults so
     * it exists for later runs. */
    config_path(cfg_path, sizeof(cfg_path));
    if (!config_load(&cfg, cfg_path))
        config_save(&cfg, cfg_path);
    if (rom_dir) snprintf(cfg.rom_dir, sizeof(cfg.rom_dir), "%s", rom_dir);
    if (disk_path) snprintf(cfg.disk_path, sizeof(cfg.disk_path), "%s", disk_path);
    if (tape_path) snprintf(cfg.tape_path, sizeof(cfg.tape_path), "%s", tape_path);
    if (cart_path) snprintf(cfg.cart_path, sizeof(cfg.cart_path), "%s", cart_path);
    if (picotron_arg) cfg.picotron_enabled = true;
    if (picotron_modem_arg) cfg.picotron_link = 1;
    if (picotron_tcp_arg > 0 && picotron_tcp_arg < 65536) {
        snprintf(cfg.picotron_rs232, sizeof(cfg.picotron_rs232), "tcp");
        cfg.picotron_rs232_port = picotron_tcp_arg;
    }
    g_boot_trace = getenv("C128_BOOT_TRACE") != NULL;
    g_sid_trace = getenv("C128_SID_TRACE") != NULL;
    g_debug_enabled = g_boot_trace;
    if (getenv("C128_SAVE_PPM"))
        g_save_ppm = strdup(getenv("C128_SAVE_PPM"));
    if (getenv("C128_SAVE_FRAME"))
        g_save_ppm_frame = atoi(getenv("C128_SAVE_FRAME"));

    net_compat_init();  /* WSAStartup on Windows; no-op elsewhere */
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, cfg.joystick_hidapi ? "1" : "0");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    atexit(SDL_Quit);

    notify_init();
    notify_set_mode(cfg.notify_mode);

    /* The framebuffers make C128 larger than Windows' default thread stack.
     * This is the single machine instance for the lifetime of the process. */
    static C128 c;
    c128_init(&c, &cfg);

    if (display_init(&c.display, "1986 — Commodore C128DCR", cfg.scale) != 0) {
        fprintf(stderr, "display_init failed\n");
        return 1;
    }
    display_set_smoothing(&c.display, cfg.smoothing);
    display_set_crt(&c.display, cfg.crt_enabled, cfg.crt_scanlines,
                    cfg.crt_brightness, cfg.crt_contrast,
                    cfg.crt_red, cfg.crt_green, cfg.crt_blue);
    display_set_one_display(&c.display, cfg.one_display);

    SDL_AudioStream *audio_stream = NULL;
    if (!no_throttle) {
        SDL_AudioSpec audio_spec = {
            .format = SDL_AUDIO_S16, .channels = 1, .freq = SID_SAMPLE_RATE
        };
        audio_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,
                                                 &audio_spec, NULL, NULL);
        if (!audio_stream || !SDL_ResumeAudioStreamDevice(audio_stream)) {
            fprintf(stderr, "1986: SID audio unavailable: %s\n", SDL_GetError());
            if (audio_stream) SDL_DestroyAudioStream(audio_stream);
            audio_stream = NULL;
        }
    }

    /* Replay the same camera-shutter sample used by 1983 and 1984 on F4.
     * Keep it on a separate SDL stream so it mixes with the SID. */
    SDL_AudioStream *sfx_stream = NULL;
    Uint8 *sfx_buf = NULL;
    Uint32 sfx_buf_len = 0;
    {
        SDL_AudioSpec sfx_spec;
        SDL_IOStream *io = SDL_IOFromConstMem(shutter_wav, shutter_wav_len);
        if (io && SDL_LoadWAV_IO(io, true, &sfx_spec, &sfx_buf, &sfx_buf_len)) {
            sfx_stream = SDL_OpenAudioDeviceStream(
                SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &sfx_spec, NULL, NULL);
            if (sfx_stream && !SDL_ResumeAudioStreamDevice(sfx_stream)) {
                SDL_DestroyAudioStream(sfx_stream);
                sfx_stream = NULL;
            }
        }
    }

    /* Per-drive activity LEDs in the bottom bar of either display window. */
    leds_set_enabled(LED_FDC_A, true);
    leds_set_enabled(LED_FDC_B, cfg.second_drive);
    leds_set_enabled(LED_CPU_8502, true);
    leds_set_enabled(LED_CPU_Z80, true);
    leds_set_cpu_frequency(cfg.fast ? 2 : 1);
    leds_set_z80_frequency(cfg.double_z80_frequency ? 4 : 2);

    /* Load ROMs into the machine (optional at this stage). Default to the
     * executable's directory's "roms" subdirectory when no ROM dir is
     * configured. */
    {
        char rom_default[CONFIG_PATH_MAX];
        const char *dir = cfg.rom_dir[0] ? cfg.rom_dir : NULL;
        const char *base = NULL;
        if (!dir) {
            base = SDL_GetBasePath();
            if (base) {
                snprintf(rom_default, sizeof(rom_default), "%s/roms", base);
                SDL_PathInfo info;
                if (SDL_GetPathInfo(rom_default, &info) &&
                    info.type == SDL_PATHTYPE_DIRECTORY)
                    dir = rom_default;
            }
            if (!dir) dir = ROM_INSTALL_DIR;
        }
        int n = mem_load_c128_roms(&c.mem, dir);
        if (n == 0) {
            fprintf(stderr, "1986: no C128DCR ROMs found in '%s' (boot will not start)\n", dir);
            notify_post("NO ROMS FOUND");
        } else {
            fprintf(stderr, "1986: loaded %d ROM image(s) from '%s'\n", n, dir);
        }
        /* The independent 1571CR core owns the optional DOS ROM. */
        char drive_rom_path[CONFIG_PATH_MAX];
        int drive_rom_len = snprintf(drive_rom_path, sizeof(drive_rom_path),
                                     "%s/dos1571cr.bin", dir);
        if (drive_rom_len > 0 && (size_t)drive_rom_len < sizeof(drive_rom_path) &&
            drive1571cr_load_rom(&c.integrated_drive, drive_rom_path)) {
            fprintf(stderr, "1986: loaded 1571CR DOS ROM from '%s'\n", drive_rom_path);
            if (!drive1571cr_load_rom(&c.second_real_drive, drive_rom_path))
                fprintf(stderr, "1986: could not load second 1571CR DOS ROM\n");
        } else if (cfg.real_disk_drive && (cfg.drive_type == 1571 ||
                   (cfg.second_drive && cfg.drive2_type == 1571))) {
            fprintf(stderr, "1986: 1571CR DOS ROM missing/invalid in '%s' (32 KiB required)\n", dir);
        }
        static const char *names1581[] = {"dos1581.bin", "dos1581-318045-02.bin"};
        for (unsigned i = 0; i < sizeof(names1581) / sizeof(names1581[0]); ++i) {
            int npath = snprintf(drive_rom_path, sizeof(drive_rom_path), "%s/%s", dir, names1581[i]);
            if (npath > 0 && (size_t)npath < sizeof(drive_rom_path) &&
                drive1581_load_rom(&c.real1581[0], drive_rom_path)) {
                if (!drive1581_load_rom(&c.real1581[1], drive_rom_path))
                    fprintf(stderr, "1986: could not load second 1581 DOS ROM\n");
                fprintf(stderr, "1986: loaded 1581 DOS ROM from '%s'\n", drive_rom_path);
                break;
            }
        }
        if (!c.real1581[0].rom_loaded && cfg.real_disk_drive &&
            (cfg.drive_type == 1581 || (cfg.second_drive && cfg.drive2_type == 1581)))
            fprintf(stderr, "1986: 1581 DOS ROM missing/invalid in '%s' (dos1581.bin, 32 KiB required)\n", dir);
        if (cfg.disk_path[0] && drive_attach_disk(&c.drive, cfg.disk_path) != 0)
            fprintf(stderr, "1986: could not attach drive media '%s'\n", cfg.disk_path);
        if (cfg.disk2_path[0] && drive_attach_disk(&c.drive2, cfg.disk2_path) != 0)
            fprintf(stderr, "1986: could not attach second-drive media '%s'\n",
                    cfg.disk2_path);
        if (cfg.tape_path[0]) {
            if (!c128_mount_tape(&c, cfg.tape_path))
                fprintf(stderr, "1986: could not attach TAP/T64 tape '%s'\n",
                        cfg.tape_path);
            else if (tape_autoplay && tape_play_frame <= 0) tape_play(&c.tape);
        }
        if (cfg.cart_path[0]) {
            CartridgeResult result = cartridge_attach(&c.mem.cart, cfg.cart_path);
            if (result != CART_OK) {
                fprintf(stderr, "1986: cartridge '%s': %s\n", cfg.cart_path,
                        cartridge_result_name(result));
                notify_post("%s", cartridge_result_name(result));
                cfg.cart_path[0] = '\0';
                config_save(&cfg, cfg_path);
            } else {
                notify_post("CARTRIDGE LOADED - F10 SWITCHES DISPLAY");
            }
        }
        if (cfg.u36_path[0] && !mem_attach_u36(&c.mem, cfg.u36_path)) {
            fprintf(stderr, "1986: invalid U36 ROM '%s' (expected raw 8/16/32 KiB)\n",
                    cfg.u36_path);
            notify_post("INVALID U36 ROM IMAGE");
            cfg.u36_path[0] = '\0';
            config_save(&cfg, cfg_path);
        }
    }

    if (!c128_set_c64_test_mode(&c, cfg.c64_test_mode) &&
        cfg.c64_test_mode) {
        fprintf(stderr, "1986: C64 test mode enabled but BASIC64/KERNAL64 ROMs are missing\n");
        notify_post("C64 TEST MODE NEEDS BASIC64 AND KERNAL64 ROMS");
    }

    /* Power up after ROMs are loaded so the reset vector comes from the
     * KERNAL and volatile RAM receives its hardware startup pattern. */
    c.col_mode_80 = cfg.col_mode_80;
    c128_configure_real_drives(&c);
    c128_power_cycle(&c);
    display_focus_active(&c.display);

    /* Patch the KERNAL ROM with the IEC serial traps (like VICE) so the boot
     * does not block waiting for the serial/disk bus, and forward the IEC
     * (LISTEN/TALK/send/receive) calls to the pluggable disk drive. */
    IecCallbacks iec = {
        .ctx = &c,
        .force_slow_serial = true,
        .attention = c128_iec_attention,
        .send = c128_iec_send,
        .receive = c128_iec_receive,
        .take_status = c128_iec_take_status,
        .c64_mode = iec_c64_mode,
    };
    if (c.drive_raw_iec) {
        fprintf(stderr, "1986: drive 1: %d on line-level IEC #%u%s\n",
                c.real_drive_type[0], c.iec_bus.drive_unit,
                c.real_drive_type[0] == 1581 ? " (D81)" : "");
        if (c.drive2_raw_iec)
            fprintf(stderr, "1986: drive 2: %d on line-level IEC #%u%s\n",
                    c.real_drive_type[1], c.iec_bus.drive2_unit,
                    c.real_drive_type[1] == 1581 ? " (D81)" : "");
    }
    else {
        if (cfg.real_disk_drive)
            fprintf(stderr, "1986: real-drive backend unavailable; using fast virtual drive\n");
        cpu_install_iec_traps(c.mem.kernal, &iec);
        if (mem_c64_roms_loaded(&c.mem))
            cpu_install_c64_iec_traps(c.mem.c64_kernal, &iec);
    }

    if (snapshot_path) {
        SnapshotResult result = snapshot_load(&c, snapshot_path);
        if (result != SNAPSHOT_OK) {
            fprintf(stderr, "1986: could not load snapshot '%s': %s\n",
                    snapshot_path, snapshot_result_name(result));
            display_destroy(&c.display);
            return 1;
        }
        fprintf(stderr, "1986: loaded snapshot '%s'\n", snapshot_path);
    }

    /* Power-on and snapshot restore establish which 40/80 output is selected.
     * In separate-window mode, startup fullscreen must follow that selection. */
    if (cfg.fullscreen && !display_set_fullscreen(&c.display, true))
        fprintf(stderr, "1986: could not enter fullscreen: %s\n", SDL_GetError());

    Overlay overlay;
    overlay_init(&overlay, &cfg, &c);

    Monitor *monitor = monitor_create(&c);
    Paste paste;
    paste_init(&paste);
    bool paste_started = false;
    if (paste_arg && paste_frame <= 0) {
        paste_text(&paste, paste_arg);
        paste_started = true;
    }

    if (gif_out)
        start_video_capture(gif_out, cfg.gif_width, cfg.gif_fps,
                            cfg.unified_capture);

    bool running = true;
    SDL_Window *mouse_captured = NULL;
    SDL_Gamepad *gamepad = open_first_gamepad();
    GamepadAxes gamepad_axes = {0};
    bool pc_shift_held = false;
    bool startup_focus_placed = false;
    bool drive_warp_audio_muted = false;
    FramePacer frame_pacer;
    frame_pacer_init(&frame_pacer, SDL_GetTicksNS());

    while (running) {
        uint64_t emulated_frame_ns = c128_cycles_to_ns(&c, 0);
        /* --- Event processing --- */
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_GAMEPAD_ADDED && !gamepad) {
                gamepad = SDL_OpenGamepad(ev.gdevice.which);
                continue;
            }
            if (ev.type == SDL_EVENT_GAMEPAD_REMOVED && gamepad &&
                SDL_GetGamepadID(gamepad) == ev.gdevice.which) {
                SDL_CloseGamepad(gamepad);
                gamepad = open_first_gamepad();
                joyports_set_joystick(&c.joyports, 0, 0);
                joyports_set_joystick(&c.joyports, 1, 0);
                continue;
            }
            unsigned input_port = (unsigned)(cfg.main_input_port - 1);
            bool mouse_mode = cfg.joy_port_mode[input_port] == JOYPORT_MOUSE;
            if (mouse_captured && (overlay_is_visible(&overlay) || !mouse_mode ||
                (ev.type == SDL_EVENT_WINDOW_FOCUS_LOST &&
                 ev.window.windowID == SDL_GetWindowID(mouse_captured))))
                release_mouse(&mouse_captured, &c.joyports);
            if (ev.type == SDL_EVENT_QUIT) {
                running = false;
            } else if (ev.type == SDL_EVENT_WINDOW_RESIZED ||
                       ev.type == SDL_EVENT_WINDOW_SHOWN) {
                /* Nothing special — renderer resizes automatically. */
            } else if (ev.type == SDL_EVENT_MOUSE_MOTION) {
                if (mouse_captured && ev.motion.windowID == SDL_GetWindowID(mouse_captured))
                    joyports_mouse_motion(&c.joyports, input_port,
                                          (int)ev.motion.xrel, (int)ev.motion.yrel);
                else leds_set_mouse_position(ev.motion.x, ev.motion.y, true);
            } else if (ev.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
                leds_set_mouse_position(0, 0, false);
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                SDL_Window *target = display_active_window(&c.display);
                if (!c.paused && !overlay_is_visible(&overlay) && mouse_mode && target &&
                    ev.button.windowID == SDL_GetWindowID(target)) {
                    if (!mouse_captured && SDL_SetWindowRelativeMouseMode(target, true))
                        mouse_captured = target;
                    if (mouse_captured && (ev.button.button == SDL_BUTTON_LEFT ||
                                           ev.button.button == SDL_BUTTON_RIGHT))
                        joyports_mouse_button(&c.joyports, input_port,
                            ev.button.button == SDL_BUTTON_RIGHT, true);
                    continue;
                }
            } else if (ev.type == SDL_EVENT_MOUSE_BUTTON_UP) {
                if (mouse_captured && ev.button.windowID == SDL_GetWindowID(mouse_captured)) {
                    if (ev.button.button == SDL_BUTTON_LEFT || ev.button.button == SDL_BUTTON_RIGHT)
                        joyports_mouse_button(&c.joyports, input_port,
                            ev.button.button == SDL_BUTTON_RIGHT, false);
                    continue;
                }
            }

            if (monitor_handle_event(monitor, &ev)) continue;

            if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                (ev.window.windowID == SDL_GetWindowID(c.display.window) ||
                 (c.display.vdc_window &&
                  ev.window.windowID == SDL_GetWindowID(c.display.vdc_window)))) {
                running = false;
                continue;
            }

            /* In two-window mode, clicking or Alt-Tabbing to either display
             * makes that display the selected 40/80 output. Ignore the focus
             * events generated while the initial windows are being shown. */
            if (ev.type == SDL_EVENT_WINDOW_FOCUS_GAINED &&
                startup_focus_placed && !c.display.one_display &&
                SDL_GetKeyboardFocus() &&
                ev.window.windowID == SDL_GetWindowID(SDL_GetKeyboardFocus())) {
                bool col80;
                if (ev.window.windowID == SDL_GetWindowID(c.display.window))
                    col80 = false;
                else if (c.display.vdc_window &&
                         ev.window.windowID == SDL_GetWindowID(c.display.vdc_window))
                    col80 = true;
                else
                    continue;
                if (col80 != c.col_mode_80) {
                    c128_set_4080(&c, col80);
                    cfg.col_mode_80 = col80;
                    if (!config_save_column_mode(cfg_path, col80))
                        fprintf(stderr, "1986: could not save display mode to '%s'\n",
                                cfg_path);
                }
            }

            /* F9 opens overlay — release mouse capture first. */
            if (mouse_captured && ev.type == SDL_EVENT_KEY_DOWN &&
                (ev.key.scancode == SDL_SCANCODE_F9 ||
                 (ev.key.scancode == SDL_SCANCODE_RETURN &&
                  (ev.key.mod & SDL_KMOD_CTRL)))) {
                release_mouse(&mouse_captured, &c.joyports);
                if (ev.key.scancode == SDL_SCANCODE_RETURN) continue;
            }

            if (overlay_handle_event(&overlay, &ev)) {
                if (overlay.power_cycled) {
                    overlay.power_cycled = false;
                    if (audio_stream) SDL_ClearAudioStream(audio_stream);
                    paste_free(&paste);
                    paste_init(&paste);
                }
                if (mouse_captured && (overlay_is_visible(&overlay) ||
                    cfg.joy_port_mode[cfg.main_input_port - 1] != JOYPORT_MOUSE))
                    release_mouse(&mouse_captured, &c.joyports);
                continue;
            }

            if (ev.type == SDL_EVENT_KEY_DOWN) {
                bool ctrl  = (ev.key.mod & SDL_KMOD_CTRL) != 0;
                bool shift = (ev.key.mod & SDL_KMOD_SHIFT) != 0;
                bool alt   = (ev.key.mod & SDL_KMOD_ALT) != 0;
                bool fkey  = (ev.key.scancode >= SDL_SCANCODE_F1 &&
                              ev.key.scancode <= SDL_SCANCODE_F8);
                bool power_cycle_key = ev.key.scancode == SDL_SCANCODE_F5 &&
                                       ((shift && alt) || ctrl);
                if (ev.key.scancode == SDL_SCANCODE_LSHIFT ||
                    ev.key.scancode == SDL_SCANCODE_RSHIFT)
                    pc_shift_held = true;
                bool key_plus  = (ev.key.scancode == SDL_SCANCODE_EQUALS ||
                                  ev.key.scancode == SDL_SCANCODE_KP_PLUS);
                bool key_minus = (ev.key.scancode == SDL_SCANCODE_MINUS ||
                                  ev.key.scancode == SDL_SCANCODE_KP_MINUS);
                if (ctrl && (key_plus || key_minus)) {
                    cfg.scale += key_plus ? 1 : -1;
                    if (cfg.scale < 1) cfg.scale = 1;
                    if (cfg.scale > 4) cfg.scale = 4;
                    display_set_scale(&c.display, cfg.scale);
                    continue;
                }
                /* Shift+PrintScreen toggles the 40/80 column key. */
                if (shift && ev.key.scancode == SDL_SCANCODE_PRINTSCREEN) {
                    c.mem.mmu.col4080 = false;   /* key pressed -> 80-col */
                    continue;
                }
                /* Shift+F1-F8 press the C128 function keys (they're the
                 * emulator's plain F-key shortcuts otherwise). The held PC
                 * Shift must NOT also apply as a C128 Shift, or F1 would read
                 * as F2; override it with the function key's own Shift. */
                if (fkey && shift && !power_cycle_key) {
                    int row, col;
                    bool need_shift;
                    if (kbd_map_scancode(ev.key.scancode, &row, &col, &need_shift)) {
                        kbd_set(&c.kbd, KBD_LSHIFT_ROW, KBD_LSHIFT_COL, false);
                        kbd_set(&c.kbd, KBD_SHIFT_ROW, KBD_SHIFT_COL, false);
                        if (need_shift)
                            kbd_set(&c.kbd, KBD_SHIFT_ROW, KBD_SHIFT_COL, true);
                        kbd_set(&c.kbd, row, col, true);
                    }
                    continue;
                }
                if (ev.key.scancode == SDL_SCANCODE_F12) {
                    running = false;
                } else if (ev.key.scancode == SDL_SCANCODE_F1) {
                    if (mouse_captured) release_mouse(&mouse_captured, &c.joyports);
                    cfg.main_input_port = cfg.main_input_port == 1 ? 2 : 1;
                    joyports_set_joystick(&c.joyports, 0, 0);
                    joyports_set_joystick(&c.joyports, 1, 0);
                    if (!config_save_input_port(cfg_path, cfg.main_input_port))
                        fprintf(stderr, "1986: could not save host input port to '%s'\n", cfg_path);
                    notify_post("HOST INPUT: JOY PORT %d", cfg.main_input_port);
                } else if (ev.key.scancode == SDL_SCANCODE_F2) {
                    if (c.tape.kind == TAPE_NONE) notify_post("NO TAPE INSERTED");
                    else if (c.tape.play_button) {
                        tape_stop(&c.tape);
                        notify_post("TAPE STOP");
                    } else {
                        tape_play(&c.tape);
                        notify_post("TAPE PLAY");
                    }
                } else if (ev.key.scancode == SDL_SCANCODE_F3) {
                    if (c.tape.kind == TAPE_NONE) notify_post("NO TAPE INSERTED");
                    else {
                        tape_rewind(&c.tape);
                        notify_post("TAPE REWOUND");
                    }
                } else if (ev.key.scancode == SDL_SCANCODE_F8) {
                    if (monitor_is_open(monitor))
                        monitor_handle_event(monitor,
                            &(SDL_Event){.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED,
                                         .window.windowID = monitor_window_id(monitor)});
                    else
                        monitor_open(monitor);
                } else if (ev.key.scancode == SDL_SCANCODE_F11) {
                    if (!ev.key.repeat && !display_toggle_fullscreen(&c.display)) {
                        fprintf(stderr, "1986: could not toggle fullscreen: %s\n",
                                SDL_GetError());
                        notify_post("COULD NOT TOGGLE FULLSCREEN");
                    }
                } else if (ev.key.scancode == SDL_SCANCODE_F4) {
                    char path[256];
                    char tmp[256];
                    strncpy(tmp, argv[0], sizeof(tmp) - 1);
                    tmp[sizeof(tmp) - 1] = '\0';
                    snprintf(path, sizeof(path), "%s_%ld.ppm",
                             basename(tmp), (long)time(NULL));
                    display_save_ppm_active(&c.display, path);
                    if (sfx_stream && sfx_buf) {
                        SDL_ClearAudioStream(sfx_stream);
                        SDL_PutAudioStreamData(sfx_stream, sfx_buf,
                                               (int)sfx_buf_len);
                    }
                } else if (ev.key.scancode == SDL_SCANCODE_F5) {
                    /* GNOME reserves bare Alt+F5 for Unmaximize. Adding Shift
                     * avoids that exact compositor binding; Ctrl+F5 remains
                     * a fallback for environments with broader shortcuts. */
                    if (power_cycle_key) {
                        c128_power_cycle(&c);
                        notify_post("C128DCR POWER CYCLE");
                    } else {
                        c128_reset(&c);
                    }
                    if (audio_stream) SDL_ClearAudioStream(audio_stream);
                } else if (ev.key.scancode == SDL_SCANCODE_F6) {
                    if (videocap_active(&g_videocap)) {
                        stop_video_capture();
                    } else {
                        char path[256];
                        time_t t = time(NULL);
                        struct tm *lt = localtime(&t);
                        if (lt) strftime(path, sizeof(path),
                                         "1986-%Y%m%d-%H%M%S.gif", lt);
                        else snprintf(path, sizeof(path), "1986-capture.gif");
                        start_video_capture(path, cfg.gif_width, cfg.gif_fps,
                                            cfg.unified_capture);
                    }
                } else if (ev.key.scancode == SDL_SCANCODE_F7) {
                    if (c.paused) c128_debug_continue(&c);
                    else c128_debug_pause(&c);
                    if (c.paused && mouse_captured)
                        release_mouse(&mouse_captured, &c.joyports);
                    if (c.paused && audio_stream) SDL_ClearAudioStream(audio_stream);
                } else if (ev.key.scancode == SDL_SCANCODE_F10) {
                    if (mouse_captured) release_mouse(&mouse_captured, &c.joyports);
                    c128_switch_4080(&c);   /* toggle 40-col VIC <-> 80-col VDC */
                    cfg.col_mode_80 = c.col_mode_80;
                    if (cfg.display_change_reset) {
                        c128_reset(&c);
                        if (audio_stream) SDL_ClearAudioStream(audio_stream);
                    }
                    display_focus_active(&c.display);
                    if (!config_save_column_mode(cfg_path, c.col_mode_80))
                        fprintf(stderr, "1986: could not save display mode to '%s'\n",
                                cfg_path);
                } else if (ev.key.scancode == SDL_SCANCODE_V &&
                           (SDL_GetModState() & SDL_KMOD_CTRL)) {
                    char *text = SDL_GetClipboardText();
                    if (text) { paste_text(&paste, text); SDL_free(text); }
                } else if (!fkey) {
                    /* Non-function keys go to the C128 keyboard. Plain F1-F8
                     * are reserved for the emulator shortcuts above. */
                    c128_key_event(&c, ev.key.scancode, true);
                }
            } else if (ev.type == SDL_EVENT_KEY_UP) {
                if (ev.key.scancode == SDL_SCANCODE_LSHIFT ||
                    ev.key.scancode == SDL_SCANCODE_RSHIFT)
                    pc_shift_held = false;
                if (ev.key.scancode == SDL_SCANCODE_PRINTSCREEN)
                    c.mem.mmu.col4080 = !c.col_mode_80; /* restore latched key */
                bool fkey = (ev.key.scancode >= SDL_SCANCODE_F1 &&
                             ev.key.scancode <= SDL_SCANCODE_F8);
                if (fkey) {
                    /* Release a Shift+Fn key, restoring the PC Shift if it is
                     * still held (so a following letter stays shifted). */
                    int row, col;
                    bool need_shift;
                    if (kbd_map_scancode(ev.key.scancode, &row, &col, &need_shift)) {
                        kbd_set(&c.kbd, row, col, false);
                        kbd_set(&c.kbd, KBD_SHIFT_ROW, KBD_SHIFT_COL, false);
                        if (pc_shift_held)
                            kbd_set(&c.kbd, KBD_LSHIFT_ROW, KBD_LSHIFT_COL, true);
                    }
                } else {
                    c128_key_event(&c, ev.key.scancode, false);
                }
            }
        }

        /* --- Paste injection (one key per frame) --- */
        if (paste_arg && !paste_started && c128_frame_count >= paste_frame) {
            paste_text(&paste, paste_arg);
            paste_started = true;
        }
        if (tape_autoplay && tape_play_frame > 0 &&
            c128_frame_count >= tape_play_frame) {
            tape_play(&c.tape);
            tape_autoplay = false;
        }
        paste_tick(&paste, &c.kbd);

        /* --- Overlay (process async file-dialog results) --- */
        overlay_tick(&overlay);

        for (unsigned port = 0; port < 2; ++port) joyports_set_joystick(&c.joyports, port, 0);
        if (!c.paused && !overlay_is_visible(&overlay) &&
            cfg.joy_port_mode[cfg.main_input_port - 1] == JOYPORT_JOYSTICK)
            joyports_set_joystick(&c.joyports, (unsigned)(cfg.main_input_port - 1),
                                  poll_gamepad(&gamepad_axes, gamepad));

        /* --- Machine step --- */
        bool drive_warp = c128_drive_warp_active(&c);
        if (!c.paused || c.debug.step_pending) {
            int cycles = c128_frame(&c);
            /* Include both edges of a drive-busy transition so the first/last
             * accelerated frame cannot leak into the real-time audio queue. */
            drive_warp = !c.paused &&
                (drive_warp || c128_drive_warp_active(&c));
            if (audio_stream && drive_warp != drive_warp_audio_muted)
                SDL_ClearAudioStream(audio_stream);
            drive_warp_audio_muted = drive_warp;
            if (c.paused && mouse_captured)
                release_mouse(&mouse_captured, &c.joyports);
            if (c.paused && audio_stream)
                SDL_ClearAudioStream(audio_stream);
            emulated_frame_ns = c128_cycles_to_ns(&c, cycles);
            drive_monitor_mix(&c.drive_monitor, c.audio_frame, c.audio_count,
                              cfg.drive_audio_monitor && c.drive_raw_iec);
            drive_monitor_mix(&c.drive2_monitor, c.audio_frame, c.audio_count,
                              cfg.drive_audio_monitor && c.drive2_raw_iec);
            /* Discard audio during warp instead of playing disjoint samples
             * or building a backlog. Keep only a few frames queued if the
             * host stalls. SID and monitor state still advance normally. */
            if (audio_stream && !drive_warp && !c.paused && c.audio_count > 0 &&
                SDL_GetAudioStreamQueued(audio_stream) <
                    6 * (int)(SID_SAMPLE_RATE / 50) * (int)sizeof(s16))
                SDL_PutAudioStreamData(audio_stream, c.audio_frame,
                                       c.audio_count * (int)sizeof(s16));
            if (g_sid_trace && (c128_frame_count % 10) == 0) {
                long energy = 0;
                for (int i = 0; i < c.audio_count; ++i)
                    energy += labs(c.audio_frame[i]);
                fprintf(stderr, "[sid] frame=%d vol=%02X v1=%02X/%02X/%02X/%02X env=%u samples=%d energy=%ld\n",
                        c128_frame_count, c.sid.regs[0x18], c.sid.regs[0],
                        c.sid.regs[1], c.sid.regs[4], c.sid.regs[6],
                        c.sid.voice[0].env, c.audio_count, energy);
            }

            /* Optional boot-progress trace (C128_BOOT_TRACE=1). */
            if (g_boot_trace && (c128_frame_count % 10) == 0) {
                const Cpu8502 *cpu = &c.cpu;
                fprintf(stderr,
                        "[boot] frame=%d owner=%s PC=%04X SP=%02X P=%02X "
                        "ZPC=%04X ZSP=%04X CR=%02X D505=%02X c64=%d\n",
                        c128_frame_count,
                        mmu_cpu_is_8502(&c.mem.mmu) ? "8502" : "Z80",
                        cpu->pc, cpu->sp, cpu->p,
                        c.z80.pc, c.z80.sp, c.mem.mmu.mcr, c.mem.mmu.mcr5,
                        c128_is_c64_mode(&c) ? 1 : 0);
            }

            if (videocap_active(&g_videocap) &&
                !videocap_frame(&g_videocap, emulated_frame_ns,
                                c.display.pixels, c.display.vdc_pixels)) {
                fprintf(stderr, "[videocap] GIF frame encoding failed\n");
                stop_video_capture();
            }

            /* The card asked to keep its link for power-on, as its flash would. */
            if (c.picotron.save_requested) {
                c.picotron.save_requested = false;
                cfg.picotron_link = c.picotron.link_default;
                if (!config_save_picotron_link(cfg_path, cfg.picotron_link))
                    fprintf(stderr, "1986: could not save the PICOTRON link to '%s'\n", cfg_path);
            }

            /* One-shot frame capture (C128_SAVE_PPM=<path>) for visual debug. */
            if (g_save_ppm && c128_frame_count == g_save_ppm_frame) {
                display_save_ppm_active(&c.display, g_save_ppm);
                g_save_ppm = NULL;
            }

            /* Debug: stop after a fixed number of frames. */
            if (frames_arg > 0 && c128_frame_count >= frames_arg)
                running = false;
        } else {
            display_apply_greyscale(&c.display);
        }

        /* --- Notifications (fade/toast timer) --- */
        monitor_tick(monitor);
        notify_tick(20);

        /* --- Frame present --- */
        /* Show the active backend, including paired fast fallback when a DOS
         * ROM is unavailable; Media type changes cold-boot into the new model. */
        leds_set_drive_type(LED_FDC_A, c.drive_raw_iec ? c.real_drive_type[0] : 0);
        leds_set_drive_type(LED_FDC_B, c.drive2_raw_iec ? c.real_drive_type[1] : 0);
        display_upload(&c.display);
        overlay_render_drive_scope(&overlay, display_active_renderer(&c.display));
        overlay_render_tape_scope(&overlay, display_active_renderer(&c.display));
        overlay_render(&overlay, display_active_renderer(&c.display));
        display_render_function_keys(&c.display);
        if (c.paused) display_draw_paused_label(&c.display);
        notify_render(c.display.renderer);
        if (!c.display.one_display && c.display.vdc_renderer)
            notify_render(c.display.vdc_renderer);
        display_flip(&c.display);
        if (monitor_is_open(monitor)) monitor_render(monitor);
        if (!startup_focus_placed) {
            display_focus_active(&c.display);
            startup_focus_placed = true;
        }

        /* A paused machine still needs a modestly paced host loop so events
         * and the monitor remain responsive without busy-spinning. Rebase
         * after long host stalls instead of attempting an unbounded catch-up. */
        uint64_t wait_ns = frame_pacer_schedule(
            &frame_pacer, SDL_GetTicksNS(), emulated_frame_ns,
            (!no_throttle && !drive_warp) || c.paused);
        if (wait_ns) SDL_DelayNS(wait_ns);
    }

    release_mouse(&mouse_captured, &c.joyports);
    if (gamepad) SDL_CloseGamepad(gamepad);
    if (videocap_active(&g_videocap)) stop_video_capture();
    videocap_destroy(&g_videocap);
    if (sfx_stream) SDL_DestroyAudioStream(sfx_stream);
    if (sfx_buf) SDL_free(sfx_buf);
    if (audio_stream) SDL_DestroyAudioStream(audio_stream);
    if (save_snapshot_path) {
        SnapshotResult result = snapshot_save(&c, save_snapshot_path);
        if (result != SNAPSHOT_OK)
            fprintf(stderr, "1986: could not save snapshot '%s': %s\n",
                    save_snapshot_path, snapshot_result_name(result));
    }
    if (!config_save_column_mode(cfg_path, c.col_mode_80))
        fprintf(stderr, "1986: could not save display mode to '%s'\n", cfg_path);
    paste_free(&paste);
    monitor_destroy(monitor);
    overlay_quit(&overlay);
    int drive_exit_status = drive_attach_disk(&c.drive, NULL);
    if (drive_exit_status == -2)
        fprintf(stderr, "1986: unsaved 1571 GCR write at exit; original disk image was not overwritten\n");
    int drive2_exit_status = drive_attach_disk(&c.drive2, NULL);
    if (drive2_exit_status == -2)
        fprintf(stderr, "1986: unsaved drive 2 GCR write at exit; original disk image was not overwritten\n");
    c128_eject_tape(&c);
    p128_shutdown(&c.picotron);           /* closes sockets, removes the PTY alias */
    display_destroy(&c.display);
    return drive_exit_status == -2 || drive2_exit_status == -2 ? 1 : 0;
}
