#include <catch2/catch_test_macros.hpp>
#include <sys/socket.h>
#include <unistd.h>

#include "WallpaperEngine/Render/Drivers/WaylandSeat.h"

TEST_CASE ("Wayland seat keeps one pointer across capability changes") {
    // A local socket pair lets libwayland create real proxies without contacting a compositor.
    int sockets[2];
    REQUIRE (socketpair (AF_UNIX, SOCK_STREAM, 0, sockets) == 0);
    auto* display = wl_display_connect_to_fd (sockets[0]);
    REQUIRE (display);
    auto* registry = wl_display_get_registry (display);
    for (auto version : { 1u, 3u }) {
	WallpaperEngine::Render::Drivers::WaylandSeat input;
	input.seat = static_cast<wl_seat*> (wl_registry_bind (registry, 1, &wl_seat_interface, version));
	constexpr wl_pointer_listener listener {};
	input.updatePointer (WL_SEAT_CAPABILITY_POINTER, listener);
	auto* first = input.pointer;
	REQUIRE (first);
	input.updatePointer (WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD, listener);
	CHECK (input.pointer == first);
	input.updatePointer (WL_SEAT_CAPABILITY_KEYBOARD, listener);
	CHECK_FALSE (input.pointer);
	input.updatePointer (WL_SEAT_CAPABILITY_POINTER, listener);
	CHECK (input.pointer);
    }
    wl_registry_destroy (registry);
    wl_display_disconnect (display);
    close (sockets[1]);
}
