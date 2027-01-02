#pragma once

#include "WallpaperEngine/Data/Assets/Package.h"

#include <algorithm>
#include <istream>
#include <mutex>
#include <utility>

namespace WallpaperEngine::Data::Utils {
// Independent, bounded cursors over one open package, including mpv reads from its decoder threads.
class PackageStream final : public std::istream, private std::streambuf {
public:
    PackageStream (std::shared_ptr<Assets::Package> package, std::streamoff offset, std::streamoff length) :
	std::istream (this), package (std::move (package)), offset (offset), length (length) { }

    std::unique_ptr<PackageStream> take (std::streamoff bytes) {
	const auto start = position ();
	if (bytes < 0 || bytes > length - start) {
	    throw std::ios_base::failure ("Invalid package slice");
	}
	seekg (start + bytes);
	return std::make_unique<PackageStream> (package, offset + start, bytes);
    }

private:
    std::streamoff position () const { return next - (gptr () ? egptr () - gptr () : 0); }

    std::streambuf::int_type underflow () override {
	if (next == length) {
	    return std::streambuf::traits_type::eof ();
	}
	const auto count = std::min<std::streamoff> (sizeof buffer, length - next);
	{
	    std::lock_guard lock (package->mutex);
	    auto& source = package->file->base ();
	    source.clear ();
	    source.seekg (offset + next);
	    package->file->next (buffer, count);
	}
	next += count;
	setg (buffer, buffer, buffer + count);
	return std::streambuf::traits_type::to_int_type (*gptr ());
    }

    std::streampos seekoff (std::streamoff delta, std::ios_base::seekdir dir, std::ios_base::openmode) override {
	const auto base = dir == std::ios::beg ? 0 : dir == std::ios::end ? length : position ();
	if (delta < -base || delta > length - base) {
	    return -1;
	}
	const auto target = base + delta;
	if (target != position ()) {
	    next = target;
	    setg (nullptr, nullptr, nullptr);
	}
	return target;
    }

    std::streampos seekpos (std::streampos pos, std::ios_base::openmode mode) override {
	return seekoff (pos, std::ios::beg, mode);
    }

    std::shared_ptr<Assets::Package> package;
    std::streamoff offset, length, next = 0;
    char buffer[32768];
};
}
