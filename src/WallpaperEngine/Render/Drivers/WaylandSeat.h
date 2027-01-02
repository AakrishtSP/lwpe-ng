#pragma once

#include <wayland-client.h>

namespace WallpaperEngine::Render::Drivers {
struct WaylandSeat {
    wl_seat* seat = nullptr;
    wl_pointer* pointer = nullptr;
    void* driver = nullptr;

    WaylandSeat () = default;
    WaylandSeat (const WaylandSeat&) = delete;
    WaylandSeat& operator= (const WaylandSeat&) = delete;

    ~WaylandSeat () {
	releasePointer ();
	if (seat) {
	    wl_seat_destroy (seat);
	}
    }

    void updatePointer (uint32_t capabilities, const wl_pointer_listener& listener) {
	if (!(capabilities & WL_SEAT_CAPABILITY_POINTER)) {
	    releasePointer ();
	} else if (!pointer) {
	    pointer = wl_seat_get_pointer (seat);
	    wl_pointer_add_listener (pointer, &listener, driver);
	}
    }

private:
    void releasePointer () {
	if (!pointer) {
	    return;
	}
	if (wl_pointer_get_version (pointer) >= WL_POINTER_RELEASE_SINCE_VERSION) {
	    wl_pointer_release (pointer);
	} else {
	    wl_pointer_destroy (pointer);
	}
	pointer = nullptr;
    }
};
}
