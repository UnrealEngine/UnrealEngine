// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"

#include <cctype>

namespace dnac2 {

static const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

inline String<char> base64encode(const char* source, std::size_t size, MemoryResource* memRes) {
    String<char> out{memRes};

    int val = 0;
    int valb = -6;

    for (std::size_t pos = {}; pos < size; ++pos) {
        const auto c = static_cast<unsigned char>(source[pos]);
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            out.push_back(alphabet[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }

    if (valb > -6) {
        out.push_back(alphabet[((val << 8) >> (valb + 8)) & 0x3F]);
    }

    while (out.size() % 4) {
        out.push_back('=');
    }

    return out;
}

inline String<char> base64decode(const char* source, std::size_t size, MemoryResource* memRes) {
    String<char> out{memRes};

    int buffer[256];
    std::fill_n(buffer, 256, -1);
    for (int i = 0; i < 64; i++) {
        buffer[static_cast<std::size_t>(alphabet[i])] = i;
    }

    int val = 0;
    int valb = -8;

    for (std::size_t pos = {}; pos < size; ++pos) {
        const auto c = static_cast<unsigned char>(source[pos]);
        if (buffer[c] == -1) {
            break;
        }
        val = (val << 6) + buffer[c];
        valb += 6;
        if (valb >= 0) {
            out.push_back(char((val >> valb) & 0xFF));
            valb -= 8;
        }
    }

    return out;
}

}  // namespace dnac2
