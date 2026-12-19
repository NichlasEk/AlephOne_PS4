/*
 * Piglet-free native sceVideoOut presentation backend for Aleph One PS4.
 *
 * PacBrew's prebuilt libSDL2.a pulls in PS4_PigletInit (which requires
 * /sys/common/lib/libScePigletv2VSH.sprx). Here we:
 *   1. Run SDL2 with SDL_VIDEODRIVER=dummy (set in ps4/startup.cpp) so SDL2
 *      never calls PS4_PigletInit.
 *   2. Wrap SDL_CreateRenderer / SDL_RenderPresent / SDL_UpdateWindowSurface /
 *      SDL_GetWindowSurface so all software-rendered frames present directly
 *      to a triple-buffered 1280x720 BGRA8888 sceVideoOut framebuffer.
 */

#ifdef __ORBIS__

#include <SDL2/SDL.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	PS4_SCREEN_W = 1280,
	PS4_SCREEN_H = 720,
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

/* Bypass EGL surface creation inside PacBrew's PS4_CreateWindow. */
int __wrap_SDL_EGL_LoadLibrary(void* _this, const char* path, void* display, unsigned long flags) {
	(void)_this; (void)path; (void)display; (void)flags;
	return 0;
}
void* __wrap_SDL_EGL_CreateSurface(void* _this, void* nw) {
	(void)_this; (void)nw;
	return &g_dummy_gl_ctx;
}
void __wrap_SDL_EGL_DeleteSurface(void* _this, void* egl_surface) {
	(void)_this; (void)egl_surface;
}
void __wrap_SDL_EGL_DestroySurface(void* _this, void* egl_surface) {
	(void)_this; (void)egl_surface;
}
void __wrap_SDL_EGL_UnloadLibrary(void* _this) {
	(void)_this;
}
void __wrap_SDL_EGL_DeleteContext(void* _this, void* context) {
	(void)_this; (void)context;
}
int __wrap_SDL_EGL_ChooseConfig(void* _this) {
	(void)_this;
	return 0;
}

/* Real SDL functions provided by libSDL2.a */
SDL_Renderer* __real_SDL_CreateRenderer(SDL_Window* window, int index, Uint32 flags);
void __real_SDL_RenderPresent(SDL_Renderer* renderer);
SDL_Surface* __real_SDL_GetWindowSurface(SDL_Window* window);
int __real_SDL_UpdateWindowSurface(SDL_Window* window);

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

static void ps4_present_surface(SDL_Surface* src) {
	if (!src || ps4_sce_video_init() != 0) return;

	uint32_t* dst = g_buffers[g_cur_buf];

	/* Fast path: same size and 32-bit BGRA/ARGB surface */
	if (src->w == PS4_SCREEN_W && src->h == PS4_SCREEN_H && src->format->BytesPerPixel == 4 &&
	    src->format->format == SDL_PIXELFORMAT_ARGB8888) {
		const uint8_t* sp = (const uint8_t*)src->pixels;
		uint8_t* dp = (uint8_t*)dst;
		int row_bytes = PS4_SCREEN_W * 4;
		if (src->pitch == row_bytes) {
			memcpy(dp, sp, (size_t)row_bytes * PS4_SCREEN_H);
		} else {
			for (int y = 0; y < PS4_SCREEN_H; ++y) {
				memcpy(dp + (size_t)y * row_bytes, sp + (size_t)y * src->pitch, row_bytes);
			}
		}
	} else {
		/* Convert/scale into the active scanout buffer (letterboxed/centered if aspect differs) */
		memset(dst, 0, (size_t)PS4_SCREEN_W * PS4_SCREEN_H * 4);
		SDL_Surface* target = SDL_CreateRGBSurfaceWithFormatFrom(
		    dst, PS4_SCREEN_W, PS4_SCREEN_H, 32, PS4_SCREEN_W * 4, SDL_PIXELFORMAT_ARGB8888);
		if (target) {
			SDL_Rect dst_rect = {0, 0, PS4_SCREEN_W, PS4_SCREEN_H};
			SDL_BlitScaled(src, NULL, target, &dst_rect);
			SDL_FreeSurface(target);
		}
	}

	/* Keep at most (PS4_BUFFER_COUNT - 1) flips in flight so we never spam
	 * "Flip queue is full" on PS4 hardware or shadPS4. */
	if (g_flip_arg >= PS4_BUFFER_COUNT - 1) {
		OrbisKernelEvent ev;
		int num = 0;
		sceKernelWaitEqueue(g_flip_queue, &ev, 1, &num, NULL);
	}
	int64_t flip_id = ++g_flip_arg;
	sceVideoOutSubmitFlip(g_video_handle, g_cur_buf, ORBIS_VIDEO_OUT_FLIP_VSYNC, flip_id);
	g_cur_buf = (g_cur_buf + 1) % PS4_BUFFER_COUNT;
}

/* Direct ARGB8888 1280x720 present helper for the startup scenario launcher. */
int ps4_sce_video_present_argb(const uint32_t* pixels, int w, int h) {
	if (!pixels || w != PS4_SCREEN_W || h != PS4_SCREEN_H) return -1;
	if (ps4_sce_video_init() != 0) return -1;

	uint32_t* dst = g_buffers[g_cur_buf];
	memcpy(dst, pixels, (size_t)PS4_SCREEN_W * PS4_SCREEN_H * 4);

	if (g_flip_arg >= PS4_BUFFER_COUNT - 1) {
		OrbisKernelEvent ev;
		int num = 0;
		sceKernelWaitEqueue(g_flip_queue, &ev, 1, &num, NULL);
	}
	int64_t flip_id = ++g_flip_arg;
	sceVideoOutSubmitFlip(g_video_handle, g_cur_buf, ORBIS_VIDEO_OUT_FLIP_VSYNC, flip_id);
	g_cur_buf = (g_cur_buf + 1) % PS4_BUFFER_COUNT;
	return 0;
}

static SDL_Surface* ensure_sw_surface(void) {
	if (!g_sw_surface) {
		g_sw_surface = SDL_CreateRGBSurfaceWithFormat(
		    0, PS4_SCREEN_W, PS4_SCREEN_H, 32, SDL_PIXELFORMAT_ARGB8888);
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
		ps4_present_surface(g_sw_surface);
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
		ps4_present_surface(g_sw_surface);
		return 0;
	}
	return __real_SDL_UpdateWindowSurface(window);
}

#endif /* __ORBIS__ */
