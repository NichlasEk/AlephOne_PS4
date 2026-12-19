/*
 * High-performance Piglet-free native sceVideoOut presentation backend for Aleph One PS4.
 *
 * Key optimizations:
 *   1. Direct main_surface -> sceVideoOut presentation (bypasses SDL_UpdateTexture,
 *      SDL_RenderClear, SDL_RenderCopy, and RGB888->ARGB8888 conversion).
 *   2. Non-blocking flip-status checks + sub-frame coalescing so rapid HUD/menu
 *      MainScreenUpdateRect bursts never trigger multiple 16.6ms vsync stalls.
 *   3. Fast integer pixel scalers (640x360 -> 2x 1280x720 via uint64_t stores,
 *      640x480 -> centered 960x720 3:2 integer scale, 1280x720 -> direct memcpy).
 *   4. Zero Piglet / EGL dependency (replaces PacBrew's SDL_ps4piglet, SDL_ps4opengles,
 *      SDL_render_gles2, and SDL_egl objects completely).
 */

#ifdef __ORBIS__

#include <SDL2/SDL.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum {
	PS4_SCREEN_W = 1280,
	PS4_SCREEN_H = 720,
	PS4_SW_W = 640,
	PS4_SW_H = 360,
	PS4_BUFFER_COUNT = 3
};

static int g_video_handle = -1;
static OrbisKernelEqueue g_flip_queue = 0;
static void* g_dmem_base = NULL;
static off_t g_dmem_offset = 0;
static size_t g_dmem_size = 0;
static uint32_t* g_buffers[PS4_BUFFER_COUNT];
static int g_cur_buf = 0;
static int64_t g_flip_arg = 0;
static int g_video_ready = 0;

static SDL_Surface* g_sw_surface = NULL;
static SDL_Renderer* g_sw_renderer = NULL;

/* Sub-frame coalescing + perf telemetry state */
static SDL_Surface* g_dirty_surface = NULL;
static uint64_t g_last_submit_us = 0;
static uint64_t g_perf_window_us = 0;
static uint32_t g_perf_submits = 0;
static uint32_t g_perf_coalesced = 0;
static uint64_t g_perf_blit_us_sum = 0;
static int g_last_w = 0;
static int g_last_h = 0;

/* Satisfy PacBrew SDL2's internal references without loading Piglet. */
int PS4_PigletModId = 0;
int PS4_PigletInit(void) { return 0; }
void PS4_PigletExit(void) {}
int PS4_PigletShaccAvailable(void) { return 0; }

/* Replace PacBrew's SDL_ps4opengles.c.obj so SDL_CreateWindow never tries to
 * open an EGL/Piglet display on software-rendered PS4 builds. */
static int g_dummy_gl_ctx = 1;
static uint8_t g_fake_egl_data[512];

void PS4_GLES_DefaultProfileConfig(void* _this, int* mask, int* major, int* minor) {
	(void)_this;
	if (mask) *mask = 0;
	if (major) *major = 2;
	if (minor) *minor = 0;
}
int PS4_GLES_LoadLibrary(void* _this, const char* path) {
	(void)path;
	if (_this) {
		/* PacBrew SDL 2.0.18 SDL_VideoDevice::egl_data is at offset 0x5b8. */
		*(void**)((uint8_t*)_this + 0x5b8) = g_fake_egl_data;
	}
	return 0;
}
void* PS4_GLES_GetProcAddress(void* _this, const char* proc) { (void)_this; (void)proc; return NULL; }
void* PS4_GLES_CreateContext(void* _this, SDL_Window* window) { (void)_this; (void)window; return &g_dummy_gl_ctx; }
int PS4_GLES_MakeCurrent(void* _this, SDL_Window* window, void* context) { (void)_this; (void)window; (void)context; return 0; }
int PS4_GLES_SwapWindow(void* _this, SDL_Window* window) { (void)_this; (void)window; return 0; }

/* Replace PacBrew's SDL_render_gles2.c.obj and SDL_egl.c.obj completely so
 * libScePigletv2VSH.so is NOT even a dynamic NEEDED import on PS4. */
static void* ps4_null_create_renderer(SDL_Window* w, Uint32 f) {
	(void)w; (void)f;
	return NULL;
}
struct {
	void* (*CreateRenderer)(SDL_Window* window, Uint32 flags);
	SDL_RendererInfo info;
} GLES2_RenderDriver = {
	ps4_null_create_renderer,
	{ "opengles2_disabled", 0, 0, {0}, 0, 0 }
};

int SDL_EGL_LoadLibrary(void* _this, const char* path, void* display, unsigned long flags) {
	(void)_this; (void)path; (void)display; (void)flags; return 0;
}
void SDL_EGL_UnloadLibrary(void* _this) { (void)_this; }
void* SDL_EGL_CreateSurface(void* _this, void* nw) { (void)_this; (void)nw; return &g_dummy_gl_ctx; }
void SDL_EGL_DeleteSurface(void* _this, void* s) { (void)_this; (void)s; }
void SDL_EGL_DestroySurface(void* _this, void* s) { (void)_this; (void)s; }
void SDL_EGL_DeleteContext(void* _this, void* c) { (void)_this; (void)c; }
int SDL_EGL_MakeCurrent(void* _this, void* d, void* c) { (void)_this; (void)d; (void)c; return 0; }
int SDL_EGL_SetSwapInterval(void* _this, int i) { (void)_this; (void)i; return 0; }
int SDL_EGL_GetSwapInterval(void* _this) { (void)_this; return 0; }
int SDL_EGL_ChooseConfig(void* _this) { (void)_this; return 0; }

int __wrap_SDL_EGL_LoadLibrary(void* _this, const char* path, void* display, unsigned long flags) {
	(void)_this; (void)path; (void)display; (void)flags; return 0;
}
void* __wrap_SDL_EGL_CreateSurface(void* _this, void* nw) { (void)_this; (void)nw; return &g_dummy_gl_ctx; }
void __wrap_SDL_EGL_DeleteSurface(void* _this, void* s) { (void)_this; (void)s; }
void __wrap_SDL_EGL_DestroySurface(void* _this, void* s) { (void)_this; (void)s; }
void __wrap_SDL_EGL_UnloadLibrary(void* _this) { (void)_this; }
void __wrap_SDL_EGL_DeleteContext(void* _this, void* c) { (void)_this; (void)c; }
int __wrap_SDL_EGL_ChooseConfig(void* _this) { (void)_this; return 0; }

/* Real SDL functions provided by libSDL2.a */
SDL_Renderer* __real_SDL_CreateRenderer(SDL_Window* window, int index, Uint32 flags);
void __real_SDL_RenderPresent(SDL_Renderer* renderer);
SDL_Surface* __real_SDL_GetWindowSurface(SDL_Window* window);
int __real_SDL_UpdateWindowSurface(SDL_Window* window);
int __real_SDL_PollEvent(SDL_Event* event);
void __real_SDL_PumpEvents(void);

static void perf_log_line(const char* msg) {
	int fd = open("/data/alephone/alephone_ps4.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
	if (fd >= 0) {
		write(fd, msg, strlen(msg));
		write(fd, "\n", 1);
		close(fd);
	}
}

static int ps4_sce_video_init(void) {
	if (g_video_ready) return 0;

	size_t bytes = (size_t)PS4_SCREEN_W * PS4_SCREEN_H * 4 * PS4_BUFFER_COUNT;
	const size_t alignment = 0x200000;
	g_dmem_size = (bytes + alignment - 1) & ~(alignment - 1);

	g_video_handle = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, NULL);
	if (g_video_handle < 0) {
		fprintf(stderr, "[AlephOne-PS4] sceVideoOutOpen failed: 0x%x\n", g_video_handle);
		return -1;
	}

	if (sceKernelCreateEqueue(&g_flip_queue, "alephone-flip") < 0 ||
	    sceVideoOutAddFlipEvent(g_flip_queue, g_video_handle, NULL) < 0) {
		fprintf(stderr, "[AlephOne-PS4] flip equeue setup failed\n");
		return -1;
	}

	if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), g_dmem_size,
	                                  alignment, 3, &g_dmem_offset) < 0 ||
	    sceKernelMapDirectMemory(&g_dmem_base, g_dmem_size, 0x33, 0, g_dmem_offset, alignment) < 0) {
		fprintf(stderr, "[AlephOne-PS4] direct memory alloc/map failed\n");
		return -1;
	}

	memset(g_dmem_base, 0, bytes);

	void* buf_ptrs[PS4_BUFFER_COUNT];
	for (int i = 0; i < PS4_BUFFER_COUNT; ++i) {
		buf_ptrs[i] = (uint8_t*)g_dmem_base + (size_t)i * PS4_SCREEN_W * PS4_SCREEN_H * 4;
		g_buffers[i] = (uint32_t*)buf_ptrs[i];
	}

	OrbisVideoOutBufferAttribute attr;
	sceVideoOutSetBufferAttribute(&attr, 0x80000000, 1, 0, PS4_SCREEN_W, PS4_SCREEN_H, PS4_SCREEN_W);
	int rc = sceVideoOutRegisterBuffers(g_video_handle, 0, buf_ptrs, PS4_BUFFER_COUNT, &attr);
	if (rc < 0) {
		fprintf(stderr, "[AlephOne-PS4] sceVideoOutRegisterBuffers failed: 0x%x\n", rc);
		return -1;
	}

	sceVideoOutSetFlipRate(g_video_handle, 0); /* 60 Hz */
	g_cur_buf = 0;
	g_flip_arg = 0;
	g_video_ready = 1;
	fprintf(stdout, "[AlephOne-PS4] sceVideoOut initialized: %dx%d x%d BGRA8888 (Piglet-free)\n",
	        PS4_SCREEN_W, PS4_SCREEN_H, PS4_BUFFER_COUNT);
	fflush(stdout);
	return 0;
}

static int ps4_pending_flips(void) {
	if (g_flip_arg == 0) return 0;
	OrbisVideoOutFlipStatus st;
	memset(&st, 0, sizeof(st));
	if (sceVideoOutGetFlipStatus(g_video_handle, &st) < 0) {
		return 0;
	}
	int64_t diff = g_flip_arg - st.flipArg;
	if (diff < 0) diff = 0;
	return (int)diff;
}

static void ps4_wait_for_free_buffer(void) {
	while (ps4_pending_flips() >= PS4_BUFFER_COUNT - 1) {
		OrbisKernelEvent ev;
		int num = 0;
		OrbisKernelUseconds timeout = 16667;
		sceKernelWaitEqueue(g_flip_queue, &ev, 1, &num, &timeout);
	}
}

static void ps4_blit_to_scanout(SDL_Surface* src, uint32_t* dst) {
	const int sw = src->w;
	const int sh = src->h;
	const uint8_t* sp_base = (const uint8_t*)src->pixels;
	const int spitch = src->pitch;

	if (src->format->BytesPerPixel == 4 && sw == PS4_SW_W && sh == PS4_SW_H) {
		/* Ultra-fast 2x integer pixel-doubler: 640x360 -> 1280x720. */
		for (int y = 0; y < PS4_SW_H; ++y) {
			const uint32_t* sp = (const uint32_t*)(sp_base + (size_t)y * spitch);
			uint64_t* dp0 = (uint64_t*)(dst + (size_t)(y * 2) * PS4_SCREEN_W);
			uint64_t* dp1 = (uint64_t*)(dst + (size_t)(y * 2 + 1) * PS4_SCREEN_W);
			for (int x = 0; x < PS4_SW_W; ++x) {
				uint64_t p = (uint64_t)sp[x];
				uint64_t p2 = p | (p << 32);
				dp0[x] = p2;
				dp1[x] = p2;
			}
		}
		return;
	}

	if (src->format->BytesPerPixel == 4 && sw == 640 && sh == 480) {
		/* Fast 3:2 integer pillarboxed scaler: 640x480 -> 960x720 centered in 1280x720.
		 * Every 2 source pixels become 3 destination pixels; every 2 source rows become 3 rows. */
		static int cleared_bars[PS4_BUFFER_COUNT] = {0, 0, 0};
		if (!cleared_bars[g_cur_buf]) {
			memset(dst, 0, (size_t)PS4_SCREEN_W * PS4_SCREEN_H * 4);
			cleared_bars[g_cur_buf] = 1;
		}
		for (int sy = 0; sy < 480; sy += 2) {
			const uint32_t* s0 = (const uint32_t*)(sp_base + (size_t)sy * spitch);
			const uint32_t* s1 = (const uint32_t*)(sp_base + (size_t)(sy + 1) * spitch);
			int dy = (sy / 2) * 3;
			uint32_t* d0 = dst + (size_t)dy * PS4_SCREEN_W + 160;
			uint32_t* d1 = dst + (size_t)(dy + 1) * PS4_SCREEN_W + 160;
			uint32_t* d2 = dst + (size_t)(dy + 2) * PS4_SCREEN_W + 160;
			int dx = 0;
			for (int sx = 0; sx < 640; sx += 2) {
				uint32_t a0 = s0[sx], b0 = s0[sx + 1];
				uint32_t a1 = s1[sx], b1 = s1[sx + 1];
				d0[dx] = a0; d0[dx + 1] = a0; d0[dx + 2] = b0;
				d1[dx] = a0; d1[dx + 1] = a0; d1[dx + 2] = b0;
				d2[dx] = a1; d2[dx + 1] = a1; d2[dx + 2] = b1;
				dx += 3;
			}
		}
		return;
	}

	if (src->format->BytesPerPixel == 4 && sw == PS4_SCREEN_W && sh == PS4_SCREEN_H) {
		int row_bytes = PS4_SCREEN_W * 4;
		if (spitch == row_bytes) {
			memcpy(dst, sp_base, (size_t)row_bytes * PS4_SCREEN_H);
		} else {
			for (int y = 0; y < PS4_SCREEN_H; ++y) {
				memcpy((uint8_t*)dst + (size_t)y * row_bytes, sp_base + (size_t)y * spitch, row_bytes);
			}
		}
		return;
	}

	if (src->format->BytesPerPixel == 4 && sw > 0 && sh > 0) {
		/* Generic fast nearest-neighbor integer scaler (no SDL_BlitScaled overhead). */
		uint32_t x_step = (uint32_t)(((uint64_t)sw << 16) / PS4_SCREEN_W);
		uint32_t y_step = (uint32_t)(((uint64_t)sh << 16) / PS4_SCREEN_H);
		uint32_t y_acc = 0;
		for (int y = 0; y < PS4_SCREEN_H; ++y) {
			const uint32_t* sp = (const uint32_t*)(sp_base + (size_t)(y_acc >> 16) * spitch);
			uint32_t* dp = dst + (size_t)y * PS4_SCREEN_W;
			uint32_t x_acc = 0;
			for (int x = 0; x < PS4_SCREEN_W; ++x) {
				dp[x] = sp[x_acc >> 16];
				x_acc += x_step;
			}
			y_acc += y_step;
		}
		return;
	}

	/* Fallback for 8/16-bit surfaces */
	memset(dst, 0, (size_t)PS4_SCREEN_W * PS4_SCREEN_H * 4);
	SDL_Surface* target = SDL_CreateRGBSurfaceWithFormatFrom(
	    dst, PS4_SCREEN_W, PS4_SCREEN_H, 32, PS4_SCREEN_W * 4, SDL_PIXELFORMAT_ARGB8888);
	if (target) {
		SDL_Rect dst_rect = {0, 0, PS4_SCREEN_W, PS4_SCREEN_H};
		SDL_BlitScaled(src, NULL, target, &dst_rect);
		SDL_FreeSurface(target);
	}
}

static void ps4_submit_now(SDL_Surface* src) {
	if (!src || !src->pixels || ps4_sce_video_init() != 0) return;

	ps4_wait_for_free_buffer();

	uint64_t t0 = sceKernelGetProcessTime();
	ps4_blit_to_scanout(src, g_buffers[g_cur_buf]);
	uint64_t t1 = sceKernelGetProcessTime();

	int64_t flip_id = ++g_flip_arg;
	sceVideoOutSubmitFlip(g_video_handle, g_cur_buf, ORBIS_VIDEO_OUT_FLIP_VSYNC, flip_id);
	g_cur_buf = (g_cur_buf + 1) % PS4_BUFFER_COUNT;
	g_last_submit_us = t1;
	g_dirty_surface = NULL;

	/* Periodic 5s perf telemetry */
	g_last_w = src->w;
	g_last_h = src->h;
	g_perf_submits++;
	g_perf_blit_us_sum += (t1 - t0);
	if (g_perf_window_us == 0) {
		g_perf_window_us = t1;
	} else if (t1 - g_perf_window_us >= 5000000ULL) {
		uint64_t dt_us = t1 - g_perf_window_us;
		double fps = (double)g_perf_submits * 1000000.0 / (double)dt_us;
		uint64_t avg_blit = g_perf_submits ? (g_perf_blit_us_sum / g_perf_submits) : 0;
		char line[192];
		snprintf(line, sizeof(line),
		         "PERF: fps=%.1f submits=%u coalesced=%u avg_blit_us=%llu surf=%dx%d",
		         fps, g_perf_submits, g_perf_coalesced,
		         (unsigned long long)avg_blit, g_last_w, g_last_h);
		perf_log_line(line);
		g_perf_window_us = t1;
		g_perf_submits = 0;
		g_perf_coalesced = 0;
		g_perf_blit_us_sum = 0;
	}
}

void ps4_sce_clear_pending(void) {
	g_dirty_surface = NULL;
}

/* Primary entry point called directly by MainScreenUpdateRects on PS4. */
void ps4_sce_present_surface(SDL_Surface* src) {
	if (!src || ps4_sce_video_init() != 0) return;

	uint64_t now = sceKernelGetProcessTime();
	int pending = ps4_pending_flips();

	/* Coalesce redundant sub-frame MainScreenUpdateRect bursts (e.g. HUD + ViewRect
	 * in the same tick) so we never stall on multiple 16.6ms vsyncs per frame. */
	if (pending >= 1 && (now - g_last_submit_us) < 10000ULL) {
		g_dirty_surface = src;
		g_perf_coalesced++;
		return;
	}

	ps4_submit_now(src);
}

static void ps4_flush_if_dirty(void) {
	if (!g_dirty_surface || !g_video_ready) return;
	uint64_t now = sceKernelGetProcessTime();
	if (ps4_pending_flips() == 0 || (now - g_last_submit_us) >= 12000ULL) {
		ps4_submit_now(g_dirty_surface);
	}
}

int __wrap_SDL_PollEvent(SDL_Event* event) {
	ps4_flush_if_dirty();
	return __real_SDL_PollEvent(event);
}

void __wrap_SDL_PumpEvents(void) {
	ps4_flush_if_dirty();
	__real_SDL_PumpEvents();
}

/* Direct ARGB8888 1280x720 present helper for the startup scenario launcher. */
int ps4_sce_video_present_argb(const uint32_t* pixels, int w, int h) {
	if (!pixels || w != PS4_SCREEN_W || h != PS4_SCREEN_H) return -1;
	if (ps4_sce_video_init() != 0) return -1;

	ps4_wait_for_free_buffer();

	uint32_t* dst = g_buffers[g_cur_buf];
	memcpy(dst, pixels, (size_t)PS4_SCREEN_W * PS4_SCREEN_H * 4);

	int64_t flip_id = ++g_flip_arg;
	sceVideoOutSubmitFlip(g_video_handle, g_cur_buf, ORBIS_VIDEO_OUT_FLIP_VSYNC, flip_id);
	g_cur_buf = (g_cur_buf + 1) % PS4_BUFFER_COUNT;
	g_last_submit_us = sceKernelGetProcessTime();
	return 0;
}

static SDL_Surface* ensure_sw_surface(void) {
	if (!g_sw_surface) {
		g_sw_surface = SDL_CreateRGBSurfaceWithFormat(
		    0, PS4_SW_W, PS4_SW_H, 32, SDL_PIXELFORMAT_ARGB8888);
	}
	return g_sw_surface;
}

SDL_Renderer* __wrap_SDL_CreateRenderer(SDL_Window* window, int index, Uint32 flags) {
	(void)window;
	(void)index;
	(void)flags;
	if (ps4_sce_video_init() != 0) {
		return __real_SDL_CreateRenderer(window, index, flags);
	}
	SDL_Surface* surf = ensure_sw_surface();
	if (!surf) return NULL;
	g_sw_renderer = SDL_CreateSoftwareRenderer(surf);
	return g_sw_renderer;
}

void __wrap_SDL_RenderPresent(SDL_Renderer* renderer) {
	if (renderer && renderer == g_sw_renderer && g_sw_surface) {
		ps4_sce_present_surface(g_sw_surface);
		return;
	}
	__real_SDL_RenderPresent(renderer);
}

SDL_Surface* __wrap_SDL_GetWindowSurface(SDL_Window* window) {
	if (ps4_sce_video_init() == 0) {
		SDL_Surface* surf = ensure_sw_surface();
		if (surf) return surf;
	}
	return __real_SDL_GetWindowSurface(window);
}

int __wrap_SDL_UpdateWindowSurface(SDL_Window* window) {
	if (g_sw_surface && g_video_ready) {
		ps4_sce_present_surface(g_sw_surface);
		return 0;
	}
	return __real_SDL_UpdateWindowSurface(window);
}

#endif /* __ORBIS__ */
