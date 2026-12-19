#ifndef ALEPHONE_PS4_BOOST_FILESYSTEM_SHIM_HPP
#define ALEPHONE_PS4_BOOST_FILESYSTEM_SHIM_HPP

#include <boost/system/error_code.hpp>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

namespace boost {
namespace filesystem {

enum file_type {
	status_error = 0,
	file_not_found = 1,
	regular_file = 2,
	directory_file = 3,
	symlink_file = 4,
	type_unknown = 5
};

class file_status {
public:
	explicit file_status(file_type t = status_error) : type_(t) {}
	file_type type() const noexcept { return type_; }
private:
	file_type type_;
};

class path {
public:
	using value_type = char;
	using string_type = std::string;

	path() = default;
	path(const char* p) : path_(p ? p : "") {}
	path(const std::string& p) : path_(p) {}
	path(std::string&& p) : path_(std::move(p)) {}
	path(const path&) = default;
	path(path&&) = default;
	path& operator=(const path&) = default;
	path& operator=(path&&) = default;

	const std::string& native() const noexcept { return path_; }
	const char* c_str() const noexcept { return path_.c_str(); }
	const std::string& string() const noexcept { return path_; }
	std::string generic_string() const { return path_; }
	bool empty() const noexcept { return path_.empty(); }

	path filename() const {
		if (path_.empty()) return path();
		auto pos = path_.find_last_of('/');
		if (pos == std::string::npos) return *this;
		return path(path_.substr(pos + 1));
	}

	path parent_path() const {
		auto pos = path_.find_last_of('/');
		if (pos == std::string::npos) return path();
		if (pos == 0) return path("/");
		return path(path_.substr(0, pos));
	}

	path& operator/=(const path& rhs) {
		if (rhs.path_.empty()) return *this;
		if (path_.empty()) {
			path_ = rhs.path_;
			return *this;
		}
		if (path_.back() != '/' && rhs.path_.front() != '/') {
			path_ += '/';
		}
		path_ += rhs.path_;
		return *this;
	}

	path operator/(const path& rhs) const {
		path out(*this);
		out /= rhs;
		return out;
	}

	bool operator<(const path& rhs) const noexcept { return path_ < rhs.path_; }

private:
	std::string path_;
};

inline bool operator==(const path& lhs, const path& rhs) noexcept { return lhs.native() == rhs.native(); }
inline bool operator!=(const path& lhs, const path& rhs) noexcept { return lhs.native() != rhs.native(); }

inline void _set_ec(boost::system::error_code& ec, int err) noexcept {
	ec.assign(err, boost::system::generic_category());
}

inline file_status status(const path& p, boost::system::error_code& ec) noexcept {
	struct stat st;
	if (::stat(p.c_str(), &st) != 0) {
		int err = errno;
		_set_ec(ec, err);
		if (err == ENOENT || err == ENOTDIR) return file_status(file_not_found);
		return file_status(status_error);
	}
	ec.clear();
	if (S_ISDIR(st.st_mode)) return file_status(directory_file);
	if (S_ISREG(st.st_mode)) return file_status(regular_file);
	if (S_ISLNK(st.st_mode)) return file_status(symlink_file);
	return file_status(type_unknown);
}

inline file_status symlink_status(const path& p, boost::system::error_code& ec) noexcept {
	return status(p, ec);
}

inline bool exists(const path& p, boost::system::error_code& ec) noexcept {
	auto st = status(p, ec);
	return st.type() != file_not_found && st.type() != status_error;
}

inline bool is_directory(const path& p, boost::system::error_code& ec) noexcept {
	return status(p, ec).type() == directory_file;
}

inline bool is_regular_file(const path& p, boost::system::error_code& ec) noexcept {
	return status(p, ec).type() == regular_file;
}

inline bool create_directory(const path& p, boost::system::error_code& ec) noexcept {
	if (::mkdir(p.c_str(), 0777) == 0) {
		ec.clear();
		return true;
	}
	int err = errno;
	if (err == EEXIST) {
		ec.clear();
		return false;
	}
	_set_ec(ec, err);
	return false;
}

inline std::time_t last_write_time(const path& p, boost::system::error_code& ec) noexcept {
	struct stat st;
	if (::stat(p.c_str(), &st) != 0) {
		_set_ec(ec, errno);
		return static_cast<std::time_t>(0);
	}
	ec.clear();
	return st.st_mtime;
}

inline bool remove(const path& p, boost::system::error_code& ec) noexcept {
	if (::unlink(p.c_str()) == 0 || ::rmdir(p.c_str()) == 0) {
		ec.clear();
		return true;
	}
	int err = errno;
	if (err == ENOENT) {
		ec.clear();
		return false;
	}
	_set_ec(ec, err);
	return false;
}

inline void rename(const path& old_p, const path& new_p, boost::system::error_code& ec) noexcept {
	if (::rename(old_p.c_str(), new_p.c_str()) == 0) {
		ec.clear();
	} else {
		_set_ec(ec, errno);
	}
}

inline path unique_path(const path& model = "%%%%-%%%%-%%%%-%%%%") {
	static const char hex[] = "0123456789abcdef";
	static unsigned counter = 0;
	std::string out = model.string();
	unsigned seed = static_cast<unsigned>(::time(nullptr)) ^ (++counter * 2654435761u) ^
	                static_cast<unsigned>(reinterpret_cast<uintptr_t>(&out));
	for (char& ch : out) {
		if (ch == '%') {
			seed = seed * 1664525u + 1013904223u;
			ch = hex[(seed >> 24) & 0x0f];
		}
	}
	return path(out);
}

class directory_entry {
public:
	directory_entry() = default;
	explicit directory_entry(path p) : path_(std::move(p)) {}
	const filesystem::path& path() const noexcept { return path_; }
	file_status status(boost::system::error_code& ec) const noexcept {
		return filesystem::status(path_, ec);
	}
	file_status symlink_status(boost::system::error_code& ec) const noexcept {
		return filesystem::symlink_status(path_, ec);
	}
private:
	filesystem::path path_;
};

class directory_iterator {
public:
	directory_iterator() = default;
	directory_iterator(const path& p, boost::system::error_code& ec) : base_(p) {
		DIR* d = ::opendir(p.c_str());
		if (!d) {
			_set_ec(ec, errno);
			return;
		}
		ec.clear();
		dir_.reset(d, dir_closer{});
		increment(ec);
	}

	directory_iterator& increment(boost::system::error_code& ec) noexcept {
		ec.clear();
		if (!dir_) return *this;
		while (true) {
			errno = 0;
			struct dirent* ent = ::readdir(dir_.get());
			if (!ent) {
				if (errno != 0) _set_ec(ec, errno);
				dir_.reset();
				entry_ = directory_entry();
				return *this;
			}
			std::string name(ent->d_name);
			if (name == "." || name == "..") continue;
			entry_ = directory_entry(base_ / name);
			return *this;
		}
	}

	directory_iterator& operator++() {
		boost::system::error_code ec;
		return increment(ec);
	}

	const directory_entry& operator*() const noexcept { return entry_; }
	const directory_entry* operator->() const noexcept { return &entry_; }

	bool operator==(const directory_iterator& rhs) const noexcept {
		return dir_.get() == rhs.dir_.get();
	}
	bool operator!=(const directory_iterator& rhs) const noexcept {
		return dir_.get() != rhs.dir_.get();
	}

private:
	struct dir_closer {
		void operator()(DIR* d) const noexcept {
			if (d) ::closedir(d);
		}
	};
	path base_;
	std::shared_ptr<DIR> dir_;
	directory_entry entry_;
};

} // namespace filesystem
} // namespace boost

#endif /* ALEPHONE_PS4_BOOST_FILESYSTEM_SHIM_HPP */
