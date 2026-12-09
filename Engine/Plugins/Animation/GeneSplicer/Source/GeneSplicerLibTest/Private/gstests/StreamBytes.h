// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "genesplicer/types/Aliases.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <cstdint>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

// Everything written to the stream so far. Tests that tamper with a dumped pool search this for the bytes to rewrite,
// then seek the same stream to the offset they found.
inline std::vector<char> streamContents(MemoryStream* stream) {
#if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    std::vector<char> bytes(static_cast<std::size_t>(stream->size()));
#if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC diagnostic pop
#endif
    stream->seek(0u);
    if (!bytes.empty()) {
        stream->read(bytes.data(), bytes.size());
    }
    return bytes;
}

// Every integer a dumped pool stores is a big-endian uint64_t: container lengths through the archive's SizeType
// (FilteredOutputArchive), dimensions and row indices through StoredIndex. Tests build the bytes they search for or
// write with this, so no hand-written 8-byte literal can drift from that layout.
inline void appendUInt64(std::vector<char>& bytes, std::uint64_t value) {
    for (std::size_t i = sizeof(value); i > 0u; --i) {
        bytes.push_back(static_cast<char>((value >> ((i - 1u) * 8u)) & 0xFFu));
    }
}

}  // namespace gs4
