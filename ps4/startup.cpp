/*
 * Native OpenOrbis PS4 bootstrap for Aleph One.
 */

#ifdef __ORBIS__

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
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

extern "C" int ps4_launcher_choose_scenario(const char* const* names,
                                            const char* const* sources,
                                            int count);

struct ScenarioEntry {
	std::string name;
	std::string path;
	std::string source;
};

static std::vector<ScenarioEntry> discover_scenarios() {
	struct BaseRoot {
		const char* path;
		const char* label;
	};
	static const BaseRoot roots[] = {
		{"/data/alephone", "INTERNAL"},
		{"/mnt/usb0/alephone", "USB"},
		{nullptr, nullptr}
	};
	static const char* known[] = {
		"Marathon",
		"Marathon 2",
		"Marathon Infinity",
		"data",
		nullptr
	};

	std::vector<ScenarioEntry> out;
	auto already_have = [&](const std::string& name) {
		for (const auto& e : out) {
			if (e.name == name) return true;
		}
		return false;
	};

	for (int r = 0; roots[r].path; ++r) {
		for (int k = 0; known[k]; ++k) {
			std::string full = std::string(roots[r].path) + "/" + known[k];
			if (has_scenario_data(full.c_str()) && !already_have(known[k])) {
				out.push_back({known[k], full, roots[r].label});
			}
		}
		if (out.empty() && has_scenario_data(roots[r].path)) {
			out.push_back({"Marathon", roots[r].path, roots[r].label});
		}
	}
	return out;
}

extern "C" const char* alephone_ps4_find_data_dir(void) {
	static std::string chosen;
	if (!chosen.empty()) return chosen.c_str();

	auto scenarios = discover_scenarios();
	if (scenarios.size() >= 2) {
		std::vector<const char*> names;
		std::vector<const char*> sources;
		names.reserve(scenarios.size());
		sources.reserve(scenarios.size());
		for (const auto& s : scenarios) {
			names.push_back(s.name.c_str());
			sources.push_back(s.source.c_str());
		}
		int idx = ps4_launcher_choose_scenario(names.data(), sources.data(),
		                                       static_cast<int>(scenarios.size()));
		if (idx < 0 || idx >= static_cast<int>(scenarios.size())) idx = 0;
		chosen = scenarios[idx].path;
		log_line((std::string("Launcher selected: ") + scenarios[idx].name + " -> " + chosen).c_str());
		return chosen.c_str();
	}
	if (scenarios.size() == 1) {
		chosen = scenarios[0].path;
		return chosen.c_str();
	}
	chosen = "/app0/data";
	return chosen.c_str();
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
	// Launcher runs lazily on first alephone_ps4_find_data_dir() call inside main().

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

extern "C" int __real_clock_gettime(clockid_t clock, struct timespec* value);

/* OpenOrbis musl defines CLOCK_MONOTONIC as 1 (Linux), which on the PS4
 * FreeBSD kernel is CLOCK_VIRTUAL instead of real CLOCK_MONOTONIC (4). */
extern "C" int __wrap_clock_gettime(clockid_t clock, struct timespec* value) {
	return __real_clock_gettime(clock == CLOCK_MONOTONIC ? static_cast<clockid_t>(4) : clock, value);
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
