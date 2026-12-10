// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <cstdint>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace terse {

// The byte count of a transfer that returns the count itself. A stream whose read and write return a result type
// declares `std::size_t bytesOf(const ThatType&)` beside that type; StreamTraits calls bytesOf unqualified, so
// argument-dependent lookup finds it there.
constexpr std::size_t bytesOf(std::size_t bytes) noexcept {
    return bytes;
}

// Every call the archives and stream buffers make on a stream goes through here. The default assumes read and write
// return what bytesOf counts, tell and size return the position as an unsigned 64-bit integer and seek takes one. A
// stream of another shape specializes the trait for its type.
template<class TStream>
struct StreamTraits {
    static std::size_t read(TStream& stream, char* destination, std::size_t length) {
        return bytesOf(stream.read(destination, length));
    }

    static std::size_t write(TStream& stream, const char* source, std::size_t length) {
        return bytesOf(stream.write(source, length));
    }

    static void seek(TStream& stream, std::uint64_t position) {
        stream.seek(position);
    }

    static std::uint64_t tell(TStream& stream) {
        return stream.tell();
    }

    static std::uint64_t size(TStream& stream) {
        return stream.size();
    }
};

}  // namespace terse
