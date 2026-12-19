#ifndef ALEPHONE_PS4_ASIO_STUB_HPP
#define ALEPHONE_PS4_ASIO_STUB_HPP

/*
 * Minimal stub for <asio.hpp> used when building Aleph One PS4 with DISABLE_NETWORKING.
 */

#include <array>
#include <cstdint>
#include <string>

namespace asio {

class io_context {};

namespace ip {

class address_v4 {
public:
	using bytes_type = std::array<unsigned char, 4>;
	bytes_type to_bytes() const { return {0, 0, 0, 0}; }
	std::string to_string() const { return "0.0.0.0"; }
};

class address {
public:
	bool is_v4() const { return true; }
	address_v4 to_v4() const { return address_v4{}; }
	std::string to_string() const { return "0.0.0.0"; }
};

struct tcp {
	struct endpoint {
		address addr_;
		uint16_t port_ = 0;
	};
	struct socket {
		endpoint remote_endpoint() const { return endpoint{}; }
	};
	struct acceptor {};
	struct resolver {};
};

struct udp {
	struct endpoint {
		address addr_;
		uint16_t port_ = 0;
	};
	struct socket {};
	struct resolver {};
};

} // namespace ip
} // namespace asio

#endif /* ALEPHONE_PS4_ASIO_STUB_HPP */
