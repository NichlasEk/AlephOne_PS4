/*
 * Native OpenOrbis PS4 Scenario Launcher for Aleph One.
 *
 * Displayed at startup whenever 2 or more Marathon scenarios are detected
 * under /data/alephone/ or /mnt/usb0/alephone/. Uses a crisp built-in 5x7
 * bitmap font, direct 1280x720 ARGB8888 sceVideoOut output, and DualShock 4
 * input via scePad (closing the pad handle cleanly before SDL2 initializes).
 */

#ifdef __ORBIS__

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <orbis/Pad.h>
#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>
#include <orbis/libkernel.h>
#include <fcntl.h>
#include <unistd.h>

extern "C" int ps4_sce_video_present_argb(const uint32_t* pixels, int w, int h);

static void launcher_log(const char* msg) {
	int fd = ::open("/data/alephone/alephone_ps4.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
	if (fd >= 0) {
		::write(fd, msg, std::strlen(msg));
		::write(fd, "\n", 1);
		::close(fd);
	}
}

namespace {

constexpr int W = 1280;
constexpr int H = 720;

// Compact 5x7 uppercase/ASCII bitmap font (MSB = leftmost pixel).
struct Glyph {
	char ch;
	uint8_t rows[7];
};

static const Glyph FONT[] = {
	{' ', {0x00,0x00,0x00,0x00,0x00,0x00,0x00}},
	{'-', {0x00,0x00,0x00,0x1F,0x00,0x00,0x00}},
	{'.', {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C}},
	{'/', {0x01,0x02,0x04,0x04,0x08,0x10,0x00}},
	{':', {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}},
	{'[', {0x0E,0x08,0x08,0x08,0x08,0x08,0x0E}},
	{']', {0x0E,0x02,0x02,0x02,0x02,0x02,0x0E}},
	{'_', {0x00,0x00,0x00,0x00,0x00,0x00,0x1F}},
	{'0', {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}},
	{'1', {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E}},
	{'2', {0x0E,0x11,0x01,0x06,0x08,0x10,0x1F}},
	{'3', {0x1E,0x01,0x01,0x0E,0x01,0x01,0x1E}},
	{'4', {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}},
	{'5', {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E}},
	{'6', {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}},
	{'7', {0x1F,0x01,0x02,0x04,0x08,0x08,0x08}},
	{'8', {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}},
	{'9', {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C}},
	{'A', {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}},
	{'B', {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E}},
	{'C', {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}},
	{'D', {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C}},
	{'E', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}},
	{'F', {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10}},
	{'G', {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}},
	{'H', {0x11,0x11,0x11,0x1F,0x11,0x11,0x11}},
	{'I', {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}},
	{'J', {0x07,0x02,0x02,0x02,0x02,0x12,0x0C}},
	{'K', {0x11,0x12,0x14,0x18,0x14,0x12,0x11}},
	{'L', {0x10,0x10,0x10,0x10,0x10,0x10,0x1F}},
	{'M', {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}},
	{'N', {0x11,0x19,0x15,0x13,0x11,0x11,0x11}},
	{'O', {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}},
	{'P', {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10}},
	{'Q', {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}},
	{'R', {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11}},
	{'S', {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}},
	{'T', {0x1F,0x04,0x04,0x04,0x04,0x04,0x04}},
	{'U', {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}},
	{'V', {0x11,0x11,0x11,0x11,0x11,0x0A,0x04}},
	{'W', {0x11,0x11,0x11,0x15,0x15,0x1B,0x11}},
	{'X', {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11}},
	{'Y', {0x11,0x11,0x0A,0x04,0x04,0x04,0x04}},
	{'Z', {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F}},
};

const uint8_t* find_glyph(char c) {
	if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
	for (const auto& g : FONT) {
		if (g.ch == c) return g.rows;
	}
	return FONT[0].rows;
}

void fill_rect(uint32_t* fb, int x, int y, int w, int h, uint32_t col) {
	int x0 = (x < 0) ? 0 : x;
	int y0 = (y < 0) ? 0 : y;
	int x1 = (x + w > W) ? W : (x + w);
	int y1 = (y + h > H) ? H : (y + h);
	for (int py = y0; py < y1; ++py) {
		uint32_t* row = fb + py * W;
		for (int px = x0; px < x1; ++px) row[px] = col;
	}
}

void draw_rect_border(uint32_t* fb, int x, int y, int w, int h, int t, uint32_t col) {
	fill_rect(fb, x, y, w, t, col);
	fill_rect(fb, x, y + h - t, w, t, col);
	fill_rect(fb, x, y, t, h, col);
	fill_rect(fb, x + w - t, y, t, h, col);
}

void draw_text(uint32_t* fb, int x, int y, const char* text, int scale, uint32_t col) {
	if (!text) return;
	int cx = x;
	for (const char* p = text; *p; ++p) {
		const uint8_t* rows = find_glyph(*p);
		for (int r = 0; r < 7; ++r) {
			uint8_t bits = rows[r];
			for (int c = 0; c < 5; ++c) {
				if (bits & (1u << (4 - c))) {
					fill_rect(fb, cx + c * scale, y + r * scale, scale, scale, col);
				}
			}
		}
		cx += 6 * scale;
	}
}

int text_width(const char* text, int scale) {
	if (!text || !*text) return 0;
	return static_cast<int>(std::strlen(text)) * 6 * scale - scale;
}

void draw_marathon_badge(uint32_t* fb, int cx, int cy, int r, uint32_t col) {
	int r2 = r * r;
	int ir2 = (r - 5) * (r - 5);
	for (int dy = -r; dy <= r; ++dy) {
		int py = cy + dy;
		if (py < 0 || py >= H) continue;
		for (int dx = -r; dx <= r; ++dx) {
			int px = cx + dx;
			if (px < 0 || px >= W) continue;
			int d2 = dx * dx + dy * dy;
			// Broken ring with central vertical bar
			bool ring = (d2 <= r2 && d2 >= ir2) && !(dy > r / 4 && dx > -r / 4 && dx < r / 4);
			bool bar = (dx >= -3 && dx <= 3 && dy >= -r + 6 && dy <= r / 2);
			if (ring || bar) fb[py * W + px] = col;
		}
	}
}

void render_launcher(uint32_t* fb,
                     const char* const* names,
                     const char* const* sources,
                     int count,
                     int selected) {
	// Deep obsidian-teal background with subtle scanlines
	for (int y = 0; y < H; ++y) {
		uint32_t base = (y % 4 == 0) ? 0xFF070B10u : 0xFF0B121Au;
		uint32_t* row = fb + y * W;
		for (int x = 0; x < W; ++x) row[x] = base;
	}

	// Top & bottom accent bars
	fill_rect(fb, 0, 0, W, 6, 0xFF19B5C6u);
	fill_rect(fb, 0, H - 6, W, 6, 0xFF19B5C6u);

	// Title header
	draw_marathon_badge(fb, 148, 108, 34, 0xFF28E0F0u);
	draw_text(fb, 206, 78, "ALEPH ONE PS4", 5, 0xFFEAF7FAu);
	draw_text(fb, 208, 124, "SELECT SCENARIO", 2, 0xFF5DC4D1u);
	fill_rect(fb, 110, 168, W - 220, 2, 0xFF1E4854u);

	// Scenario cards
	const int card_x = 160;
	const int card_w = W - 320;
	const int card_h = 84;
	const int gap = 18;
	const int max_visible = 4;
	int scroll = 0;
	if (selected >= max_visible) scroll = selected - max_visible + 1;
	int start_y = 210;

	for (int i = 0; i < max_visible && (scroll + i) < count; ++i) {
		int idx = scroll + i;
		int cy = start_y + i * (card_h + gap);
		bool active = (idx == selected);

		fill_rect(fb, card_x, cy, card_w, card_h, active ? 0xFF12323Du : 0xFF0E1A22u);
		draw_rect_border(fb, card_x, cy, card_w, card_h, active ? 3 : 2,
		                 active ? 0xFF2CE6F5u : 0xFF233E4Au);

		if (active) {
			fill_rect(fb, card_x, cy, 10, card_h, 0xFFE8B44Cu);
		}

		draw_text(fb, card_x + 36, cy + 28, names[idx], 4,
		          active ? 0xFFFFFFFFu : 0xFF9FB8C2u);

		if (sources && sources[idx]) {
			int sw = text_width(sources[idx], 2);
			draw_text(fb, card_x + card_w - sw - 28, cy + 35, sources[idx], 2,
			          active ? 0xFFE8B44Cu : 0xFF5D7B87u);
		}
	}

	// Footer control hints
	fill_rect(fb, 110, H - 96, W - 220, 2, 0xFF1E4854u);
	const char* hints = "[UP/DOWN] SELECT    [CROSS] LAUNCH";
	int hw = text_width(hints, 2);
	draw_text(fb, (W - hw) / 2, H - 64, hints, 2, 0xFF8FB4C2u);
}

} // namespace

extern "C" int ps4_launcher_choose_scenario(const char* const* names,
                                            const char* const* sources,
                                            int count) {
	if (!names || count <= 0) return 0;
	if (count == 1) return 0;

	std::vector<uint32_t> fb(static_cast<size_t>(W) * H, 0xFF0B121Au);

	// Load internal system modules BEFORE calling sceUserService / scePad
	// (SDL2 has not initialized yet when the launcher runs).
	sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_USER_SERVICE);
	sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_PAD);
	sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SYSTEM_SERVICE);

	OrbisUserServiceInitializeParams us_params{};
	us_params.priority = ORBIS_KERNEL_PRIO_FIFO_NORMAL;
	sceUserServiceInitialize(&us_params);

	int pad_init_rc = scePadInit();
	OrbisUserServiceUserId user_id = ORBIS_USER_SERVICE_USER_ID_INVALID;
	int uid_rc = sceUserServiceGetInitialUser(&user_id);
	if (uid_rc < 0 || user_id == ORBIS_USER_SERVICE_USER_ID_INVALID) {
		user_id = 0;
	}
	int pad = scePadOpen(user_id, ORBIS_PAD_PORT_TYPE_STANDARD, 0, nullptr);
	bool opened_by_us = (pad >= 0);
	if (pad == static_cast<int>(0x80920004) /* SCE_PAD_ERROR_ALREADY_OPENED */) {
		pad = scePadGetHandle(user_id, ORBIS_PAD_PORT_TYPE_STANDARD, 0);
	}
	char dbg[192];
	std::snprintf(dbg, sizeof(dbg),
	              "Launcher: padInit=0x%x uidRc=0x%x uid=%d pad=%d owned=%d",
	              pad_init_rc, uid_rc, static_cast<int>(user_id), pad, opened_by_us ? 1 : 0);
	launcher_log(dbg);

	int selected = 0;
	uint32_t prev_buttons = 0;
	bool prev_valid = false;
	bool stick_held = false;
	bool waiting_for_release = true;
	int warmup_frames = 20; // ~0.33s grace period after launching from PS4 XMB
	int retry_cooldown = 0;

	while (true) {
		render_launcher(fb.data(), names, sources, count, selected);
		ps4_sce_video_present_argb(fb.data(), W, H);

		if (pad < 0) {
			if (retry_cooldown > 0) {
				--retry_cooldown;
				continue;
			}
			retry_cooldown = 15;
			OrbisUserServiceUserId try_uid = ORBIS_USER_SERVICE_USER_ID_INVALID;
			if (sceUserServiceGetInitialUser(&try_uid) >= 0 && try_uid != ORBIS_USER_SERVICE_USER_ID_INVALID) {
				user_id = try_uid;
			} else {
				user_id = 0;
			}
			pad = scePadOpen(user_id, ORBIS_PAD_PORT_TYPE_STANDARD, 0, nullptr);
			opened_by_us = (pad >= 0);
			if (pad == static_cast<int>(0x80920004) /* SCE_PAD_ERROR_ALREADY_OPENED */) {
				pad = scePadGetHandle(user_id, ORBIS_PAD_PORT_TYPE_STANDARD, 0);
			}
			std::snprintf(dbg, sizeof(dbg), "Launcher retry: uid=%d pad=%d owned=%d",
			              static_cast<int>(user_id), pad, opened_by_us ? 1 : 0);
			launcher_log(dbg);
			continue;
		}

		OrbisPadData data{};
		if (scePadReadState(pad, &data) >= 0) {
			uint32_t buttons = data.buttons;
			if (!prev_valid) {
				prev_buttons = buttons;
				prev_valid = true;
			}
			uint32_t pressed = buttons & ~prev_buttons;
			prev_buttons = buttons;

			if (warmup_frames > 0) {
				--warmup_frames;
				continue;
			}

			bool confirm_held = (buttons & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_OPTIONS)) != 0;
			if (waiting_for_release) {
				if (!confirm_held) {
					waiting_for_release = false;
				}
				continue;
			}

			int ly = static_cast<int>(data.leftStick.y) - 128;
			bool stick_up = (ly < -60);
			bool stick_down = (ly > 60);

			if ((pressed & ORBIS_PAD_BUTTON_UP) || (stick_up && !stick_held)) {
				selected = (selected - 1 + count) % count;
				stick_held = true;
			} else if ((pressed & ORBIS_PAD_BUTTON_DOWN) || (stick_down && !stick_held)) {
				selected = (selected + 1) % count;
				stick_held = true;
			} else if (!stick_up && !stick_down) {
				stick_held = false;
			}

			if (pressed & (ORBIS_PAD_BUTTON_CROSS | ORBIS_PAD_BUTTON_OPTIONS)) {
				break;
			}
		}
	}

	if (opened_by_us && pad >= 0) {
		scePadClose(pad);
	}
	return selected;
}

#endif /* __ORBIS__ */
