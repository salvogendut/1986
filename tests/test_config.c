#include "config.h"
#include <stdio.h>
#include <string.h>

static int failures = 0;
#define CHECK(cond, msg) do { \
    if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); failures++; } \
} while (0)

int main(void) {
    Config cfg;
    config_set_defaults(&cfg);
    CHECK(cfg.scale == 2, "default scale");
    CHECK(cfg.model == C128_MODEL_DCR, "default model DCR");
    CHECK(cfg.col_mode_80, "default display is 80 columns");
    CHECK(cfg.vdc_ram_kb == 64, "C128DCR defaults to 64K VDC RAM");
    CHECK(!cfg.reu_enabled && cfg.reu_size_kb == 512, "REU defaults off with 512K selected");
    CHECK(!cfg.picotron_enabled && cfg.picotron_page == 0xDE && !cfg.picotron_irq &&
          cfg.picotron_link == 0 && !strcmp(cfg.picotron_rs232, "pty") &&
          cfg.picotron_rs232_port == 6551 && !strcmp(cfg.picotron_pty_link, "/tmp/1986-picotron"),
          "PICOTRON card defaults off: $DE00, NMI, DB9 on a PTY");
    CHECK(!cfg.double_z80_frequency, "doubled Z80 frequency defaults off");
    CHECK(!cfg.unified_capture, "unified GIF capture defaults off");
    CHECK(!cfg.real_disk_drive, "real drive defaults off");
    CHECK(!cfg.unthrottled_drive, "automatic drive warp defaults off");
    CHECK(!cfg.drive_audio_monitor, "drive audio monitor defaults off");
    CHECK(!cfg.drive_visual_monitor, "drive visual monitor defaults off");
    CHECK(!cfg.c64_test_mode, "experimental C64 personality defaults off");
    CHECK(cfg.drive_type == 1571 && cfg.drive2_type == 1571,
          "both hardware drive types default to 1571");
    CHECK(!cfg.second_drive && cfg.drive_unit == 8 && cfg.drive2_unit == 9,
          "second drive defaults off with a distinct unit");
    CHECK(cfg.main_input_port == 2 && cfg.joy_port_mode[0] == JOYPORT_JOYSTICK &&
          cfg.joy_port_mode[1] == JOYPORT_JOYSTICK,
          "default gamepad target is joystick port 2");

    const char *path = "/tmp/1986-test.conf";
    FILE *legacy = fopen(path, "w");
    CHECK(legacy != NULL, "create legacy config");
    if (legacy) {
        fputs("scale = 4\n", legacy);
        fclose(legacy);
    }
    Config legacy_cfg;
    CHECK(config_load(&legacy_cfg, path), "load config without display mode");
    CHECK(legacy_cfg.col_mode_80,
          "config without display mode defaults to 80 columns");
    CHECK(!legacy_cfg.real_disk_drive,
          "config without real-drive selection defaults off");
    CHECK(!legacy_cfg.unthrottled_drive,
          "legacy config defaults automatic drive warp off");
    CHECK(!legacy_cfg.double_z80_frequency,
          "legacy config keeps stock Z80 frequency");
    CHECK(!legacy_cfg.reu_enabled && legacy_cfg.reu_size_kb == 512,
          "legacy config does not silently attach an expansion");
    CHECK(!legacy_cfg.second_drive && legacy_cfg.drive2_unit == 9,
          "legacy config defaults the second drive off at unit 9");

    cfg.scale = 3;
    cfg.fast = true;
    cfg.crt_enabled = true;
    cfg.col_mode_80 = false;
    cfg.vdc_ram_kb = 16;
    cfg.reu_enabled = true;
    cfg.reu_size_kb = 256;
    cfg.picotron_enabled = true;
    cfg.picotron_page = 0xDF;
    cfg.picotron_irq = true;
    cfg.picotron_link = 1;
    snprintf(cfg.picotron_rs232, sizeof(cfg.picotron_rs232), "%s", "tcp");
    cfg.picotron_rs232_port = 2323;
    snprintf(cfg.picotron_pty_link, sizeof(cfg.picotron_pty_link), "%s", "/run/user/db9");
    cfg.double_z80_frequency = true;
    cfg.unified_capture = true;
    cfg.real_disk_drive = true;
    cfg.unthrottled_drive = true;
    cfg.drive_audio_monitor = true;
    cfg.drive_visual_monitor = true;
    cfg.c64_test_mode = true;
    cfg.second_drive = true;
    cfg.drive_unit = 9;
    cfg.drive2_unit = 10;
    cfg.drive_type = 1581;
    cfg.drive2_type = 1571;
    cfg.main_input_port = 1;
    cfg.joy_port_mode[0] = JOYPORT_MOUSE;
    snprintf(cfg.disk_path, sizeof(cfg.disk_path), "%s", "keep-me.d64");
    snprintf(cfg.disk2_path, sizeof(cfg.disk2_path), "%s", "second.d81");
    snprintf(cfg.u36_path, sizeof(cfg.u36_path), "%s", "utility.rom");
    snprintf(cfg.last_disk_dir, sizeof(cfg.last_disk_dir), "%s", "/media/drive1");
    snprintf(cfg.last_disk2_dir, sizeof(cfg.last_disk2_dir), "%s", "/media/drive2");
    snprintf(cfg.last_tape_dir, sizeof(cfg.last_tape_dir), "%s", "/media/tapes");
    snprintf(cfg.last_cart_dir, sizeof(cfg.last_cart_dir), "%s", "/media/carts");
    snprintf(cfg.last_u36_dir, sizeof(cfg.last_u36_dir), "%s", "/media/roms");
    snprintf(cfg.last_snapshot_dir, sizeof(cfg.last_snapshot_dir), "%s", "/media/states");
    CHECK(config_save(&cfg, path), "config_save");

    Config back;
    CHECK(config_load(&back, path), "config_load");
    CHECK(back.scale == 3, "scale roundtrip");
    CHECK(back.fast, "fast roundtrip");
    CHECK(back.crt_enabled, "crt roundtrip");
    CHECK(!back.col_mode_80, "40-column mode roundtrip");
    CHECK(back.vdc_ram_kb == 16, "16K VDC RAM setting roundtrip");
    CHECK(back.reu_enabled && back.reu_size_kb == 256, "REU settings roundtrip");
    CHECK(back.picotron_enabled && back.picotron_page == 0xDF && back.picotron_irq &&
          back.picotron_link == 1 && !strcmp(back.picotron_rs232, "tcp") &&
          back.picotron_rs232_port == 2323 && !strcmp(back.picotron_pty_link, "/run/user/db9"),
          "PICOTRON settings roundtrip");
    CHECK(config_save_picotron_link(path, 0) && config_load(&back, path) &&
          back.picotron_link == 0 && back.picotron_rs232_port == 2323 && back.reu_size_kb == 256,
          "saving the card's power-on link keeps everything else");
    CHECK(config_save_picotron_link(path, 1) && config_load(&back, path) && back.picotron_link == 1,
          "and back to the modem");
    CHECK(back.double_z80_frequency, "doubled Z80 frequency roundtrip");
    CHECK(back.unified_capture, "unified GIF capture roundtrip");
    CHECK(back.real_disk_drive, "real-drive preference roundtrip");
    CHECK(back.unthrottled_drive, "automatic drive warp roundtrip");
    CHECK(back.drive_audio_monitor, "drive audio monitor roundtrip");
    CHECK(back.drive_visual_monitor, "drive visual monitor roundtrip");
    CHECK(back.c64_test_mode, "experimental C64 personality gate roundtrip");
    CHECK(back.drive_type == 1581 && back.drive2_type == 1571,
          "hardware type selection roundtrip");
    CHECK(back.second_drive && back.drive_unit == 9 && back.drive2_unit == 10 &&
          strcmp(back.disk2_path, "second.d81") == 0,
          "second-drive toggle, unit, and image roundtrip");
    CHECK(back.main_input_port == 1 && back.joy_port_mode[0] == JOYPORT_MOUSE,
          "input port and 1351 mode roundtrip");

    CHECK(config_save_input_port(path, 2), "F1 host-port setting saved");
    CHECK(config_load(&back, path) && back.main_input_port == 2 &&
          back.joy_port_mode[0] == JOYPORT_MOUSE && back.second_drive,
          "F1 host-port save preserves modes and other settings");
    CHECK(!config_save_input_port(path, 3), "invalid host port is rejected");
    CHECK(strcmp(back.u36_path, "utility.rom") == 0,
          "U36 ROM path roundtrip");
    CHECK(strcmp(back.last_disk_dir, "/media/drive1") == 0 &&
          strcmp(back.last_disk2_dir, "/media/drive2") == 0 &&
          strcmp(back.last_tape_dir, "/media/tapes") == 0 &&
          strcmp(back.last_cart_dir, "/media/carts") == 0 &&
          strcmp(back.last_u36_dir, "/media/roms") == 0 &&
          strcmp(back.last_snapshot_dir, "/media/states") == 0,
          "each file dialog's recent directory roundtrips independently");

    CHECK(config_save_column_mode(path, true), "save 80-column mode only");
    CHECK(config_load(&back, path), "reload 80-column mode");
    CHECK(back.col_mode_80, "80-column mode persisted");
    CHECK(back.vdc_ram_kb == 16, "mode-only save preserves VDC RAM size");
    CHECK(back.double_z80_frequency,
          "mode-only save preserves doubled Z80 frequency");
    CHECK(back.unified_capture,
          "mode-only save preserves unified GIF capture");
    CHECK(back.scale == 3, "mode-only save preserves other settings");
    CHECK(strcmp(back.disk_path, "keep-me.d64") == 0,
          "mode-only save preserves media settings");
    CHECK(strcmp(back.u36_path, "utility.rom") == 0,
          "mode-only save preserves U36 setting");
    CHECK(back.real_disk_drive,
          "mode-only save preserves real-drive preference");
    CHECK(back.unthrottled_drive,
          "mode-only save preserves automatic drive warp");
    CHECK(back.drive_audio_monitor,
          "mode-only save preserves drive audio preference");
    CHECK(back.drive_visual_monitor,
          "mode-only save preserves drive visual preference");
    CHECK(back.main_input_port == 2 && back.joy_port_mode[0] == JOYPORT_MOUSE,
          "mode-only save preserves F1 input port and mouse mode");
    CHECK(back.second_drive && back.drive2_unit == 10 &&
          strcmp(back.disk2_path, "second.d81") == 0,
          "mode-only save preserves second-drive media settings");
    CHECK(back.c64_test_mode,
          "mode-only save preserves experimental C64 personality gate");

    CHECK(config_save_column_mode(path, false), "save 40-column mode only");
    CHECK(config_load(&back, path), "reload 40-column mode");
    CHECK(!back.col_mode_80, "40-column mode persisted");
    CHECK(back.reu_enabled && back.reu_size_kb == 256,
          "display-only config save preserves REU preferences");

    FILE *collision = fopen(path, "w");
    CHECK(collision != NULL, "create unit-collision config");
    if (collision) {
        fputs("drive_unit = 10\ndrive2_unit = 10\nsecond_drive = 1\n"
              "vdc_ram_kb = 32\ndrive_type = 999\ndrive2_type = 0\nreu_size_kb = -1\n"
              "picotron_rs232 = serial\npicotron_rs232_port = 70000\n", collision);
        fclose(collision);
    }
    CHECK(config_load(&back, path) && back.drive_unit == 10 &&
          back.drive2_unit == 8,
          "loading a colliding unit assignment chooses a distinct unit");
    CHECK(back.vdc_ram_kb == 64, "invalid VDC RAM size falls back to DCR default");
    CHECK(back.reu_size_kb == 512, "invalid REU size defaults to 512K");
    CHECK(!strcmp(back.picotron_rs232, "pty") && back.picotron_rs232_port == 6551,
          "invalid PICOTRON DB9 backend and port fall back to the defaults");
    CHECK(back.drive_type == 1571 && back.drive2_type == 1571,
          "invalid hardware drive types fall back to 1571");

    remove(path);

    if (failures == 0) { printf("test-config: OK\n"); return 0; }
    printf("test-config: %d failure(s)\n", failures);
    return 1;
}
