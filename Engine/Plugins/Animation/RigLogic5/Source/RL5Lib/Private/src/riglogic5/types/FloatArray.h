// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "riglogic5/TypeDefs.h"

#include <cstddef>
#include <cstring>

namespace rl5 {

struct FloatArray {
    DefaultInitVector<float> fp32;
    DefaultInitVector<std::uint16_t> fp16;

    explicit FloatArray(MemoryResource* memRes) :
        fp32{memRes},
        fp16{memRes} {
    }

    template<typename T>
    typename std::enable_if<std::is_same<T, float>::value, T*>::type data() {
        return fp32.data();
    }

    template<typename T>
    typename std::enable_if<std::is_same<T, std::uint16_t>::value, T*>::type data() {
        return fp16.data();
    }

    template<typename T>
    typename std::enable_if<std::is_same<T, float>::value, const T*>::type data() const {
        return fp32.data();
    }

    template<typename T>
    typename std::enable_if<std::is_same<T, std::uint16_t>::value, const T*>::type data() const {
        return fp16.data();
    }

    template<typename T>
    typename std::enable_if<std::is_same<T, float>::value, std::size_t>::type size() const {
        return fp32.size();
    }

    template<typename T>
    typename std::enable_if<std::is_same<T, std::uint16_t>::value, std::size_t>::type size() const {
        return fp16.size();
    }

    // `newSize` values of an empty array: the first `overwritten` of them as allocated, for the caller to write before any
    // read, the rest zero.
    template<typename T>
    typename std::enable_if<std::is_same<T, float>::value, void>::type resize(std::size_t newSize,
                                                                              std::size_t overwritten = 0ul) {
        resizeOf(&fp32, newSize, overwritten);
    }

    template<typename T>
    typename std::enable_if<std::is_same<T, std::uint16_t>::value, void>::type resize(std::size_t newSize,
                                                                                      std::size_t overwritten = 0ul) {
        resizeOf(&fp16, newSize, overwritten);
    }

private:
    template<typename TVector>
    static void resizeOf(TVector* values, std::size_t newSize, std::size_t overwritten) {
        assert(values->empty() && (overwritten <= newSize));
        values->resize(newSize);
        if (newSize != overwritten) {
            std::memset(values->data() + overwritten, 0, (newSize - overwritten) * sizeof(typename TVector::value_type));
        }
    }
};

}  // namespace rl5
