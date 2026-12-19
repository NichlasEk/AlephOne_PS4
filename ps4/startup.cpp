/*
 * Native OpenOrbis PS4 bootstrap for Aleph One.
 */

#ifdef __ORBIS__

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>
#include <vector>

#include <orbis/Sysmodule.h>
#include <orbis/UserService.h>

static void ensure_dir(const char* path) {
	::mkdir(path, 0777);
}

static bool dir_exists(const char* path) {
	struct stat st;
	return ::stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool file_exists(const char* path) {
	struct stat st;
	return ::stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static void log_line(const char* msg) {
	int fd = ::open("/data/alephone/alephone_ps4.log", O_WRONLY | O_CREAT | O_APPEND, 0666);
	if (fd >= 0) {
		::write(fd, msg, std::strlen(msg));
		::write(fd, "\n", 1);
		::close(fd);
	}
	std::fprintf(stdout, "[AlephOne-PS4] %s\n", msg);
	std::fflush(stdout);
}

static bool has_scenario_data(const char* dir) {
	if (!dir_exists(dir)) return false;
	const char* probes[] = {
		"Map", "Map.sceA", "Map.scen", "Shapes", "Shapes.shpA", "Shapes.shps",
		"Sounds", "Sounds.sndA", "Sounds.sndz", "Images", "Images.imgA",
		"Marathon.appl", "Physics.phys", "Plugins", nullptr
	};
	for (int i = 0; probes[i]; ++i) {
		std::string p = std::string(dir) + "/" + probes[i];
		if (file_exists(p.c_str()) || dir_exists(p.c_str())) {
			return true;
		}
	}
	return false;
}

extern "C" const char* alephone_ps4_find_data_dir(void) {
	static const char* candidates[] = {
		"/data/alephone/Marathon",
		"/data/alephone/Marathon 2",
		"/data/alephone/Marathon Infinity",
		"/data/alephone/data",
		"/data/alephone",
		"/mnt/usb0/alephone/Marathon",
		"/mnt/usb0/alephone/Marathon 2",
		"/mnt/usb0/alephone/Marathon Infinity",
		"/mnt/usb0/alephone/data",
		"/mnt/usb0/alephone",
		"/app0/data",
		nullptr
	};
	for (int i = 0; candidates[i]; ++i) {
		if (has_scenario_data(candidates[i])) {
			return candidates[i];
		}
	}
	return "/app0/data";
}

extern "C" void alephone_ps4_init(void) {
	static bool initialized = false;
	if (initialized) return;
	initialized = true;

	ensure_dir("/data");
	ensure_dir("/data/alephone");
	ensure_dir("/data/alephone/Saved Games");
	ensure_dir("/data/alephone/Quick Saves");
	ensure_dir("/data/alephone/Screenshots");
	ensure_dir("/data/alephone/Image Cache");
	ensure_dir("/data/alephone/Recordings");
	ensure_dir("/data/alephone/Plugins");

	::setenv("HOME", "/data", 1);

	OrbisUserServiceInitializeParams params{};
	params.priority = ORBIS_KERNEL_PRIO_FIFO_NORMAL;
	sceUserServiceInitialize(&params);

	log_line("=== Aleph One PS4 startup ===");
	const char* data_dir = alephone_ps4_find_data_dir();
	log_line((std::string("Detected data dir: ") + data_dir).c_str());

	// Hint SDL2 to use dummy video driver (our ps4_video_sce.c presents via sceVideoOut
	// without requiring Piglet) and software rendering.
	::setenv("SDL_VIDEODRIVER", "dummy", 1);
	::setenv("SDL_RENDER_DRIVER", "software", 1);
	::setenv("SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1", 0);
}

__attribute__((constructor(101)))
static void alephone_ps4_ctor() {
	alephone_ps4_init();
}

/* shadPS4 stubs access() to return 0 unconditionally, which tricks Aleph One
 * into thinking missing files (e.g. Cache.ini, Preferences) exist. */
extern "C" int __wrap_access(const char* path, int mode) {
	if (!path) {
		errno = EFAULT;
		return -1;
	}
	struct stat st;
	if (::stat(path, &st) != 0) {
		return -1;
	}
	(void)mode;
	return 0;
}

#endif /* __ORBIS__ */
