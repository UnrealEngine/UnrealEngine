// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "tersetests/Defs.h"
#include "tersetests/archives/binary/Common.h"
#include "tersetests/archives/json/Common.h"

#include "terse/archives/binary/InputArchive.h"
#include "terse/archives/binary/OutputArchive.h"
#include "terse/archives/json/InputArchive.h"
#include "terse/archives/json/OutputArchive.h"
#include "terse/types/StreamTraits.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace {

// The stream operations are reachable through StreamTraits alone, so an archive or stream buffer calling a stream
// directly does not compile.
template<class TStream>
struct Storage {

    Storage() :
        position{} {
    }

    std::vector<char> data;
    std::size_t position;

protected:
    std::size_t transferIn(char* destination, std::size_t length) {
        const std::size_t bytesToRead = std::min(data.size() - position, length);
        std::memcpy(destination, data.data() + position, bytesToRead);
        position += bytesToRead;
        return bytesToRead;
    }

    std::size_t transferOut(const char* source, std::size_t length) {
        if (data.size() < position + length) {
            data.resize(position + length);
        }
        std::memcpy(data.data() + position, source, length);
        position += length;
        return length;
    }

    void seek(std::uint64_t position_) {
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
        position = static_cast<std::size_t>(position_);
#if !defined(__clang__) && defined(__GNUC__)
    #pragma GCC diagnostic pop
#endif
    }

    std::uint64_t tell() {
        return position;
    }

    std::uint64_t size() {
        return data.size();
    }
};

// A stream whose read and write return the byte count itself
struct ByteCountStream : Storage<ByteCountStream> {
private:
    friend struct terse::StreamTraits<ByteCountStream>;

    std::size_t read(char* destination, std::size_t length) {
        return transferIn(destination, length);
    }

    std::size_t write(const char* source, std::size_t length) {
        return transferOut(source, length);
    }
};

// A transfer's verdict together with the bytes it moved, the shape TRiO 5 returns
struct Verdict {
    int status;
    std::size_t bytes;

    explicit operator bool() const {
        return status == 0;
    }
};

std::size_t bytesOf(const Verdict& verdict) {
    return verdict.bytes;
}

// A stream whose read and write return a Verdict, which the bytesOf beside it counts
struct VerdictStream : Storage<VerdictStream> {
private:
    friend struct terse::StreamTraits<VerdictStream>;

    Verdict read(char* destination, std::size_t length) {
        return Verdict{0, transferIn(destination, length)};
    }

    Verdict write(const char* source, std::size_t length) {
        return Verdict{0, transferOut(source, length)};
    }
};

template<class TStream>
void roundTripThroughBinaryArchives() {
    TStream stream;

    OffsetUtilizer source;
    source.a = 1234;
    source.b = 'x';
    source.c = "abcd";
    source.firstInt = 256;
    source.secondInt = 1024;
    terse::BinaryOutputArchive<TStream> output{&stream};
    output(source);
    ASSERT_TRUE(output.isOk());

    stream.position = 0ul;
    OffsetUtilizer dest;
    terse::BinaryInputArchive<TStream> input{&stream};
    input(dest);
    ASSERT_TRUE(input.isOk());

    ASSERT_EQ(dest.a, source.a);
    ASSERT_EQ(dest.b, source.b);
    ASSERT_EQ(dest.c, source.c);
    ASSERT_EQ(dest.firstInt, source.firstInt);
    ASSERT_EQ(dest.secondInt, source.secondInt);
    ASSERT_EQ(dest.first.value, source.first.value);
    ASSERT_EQ(dest.second.value, source.second.value);
}

template<class TStream>
void roundTripThroughJSONArchives() {
    TStream stream;

    JSONStruct source = {127, 255, 32767, 65535, 2147483647, 4294967295};
    terse::JSONOutputArchive<TStream> output{&stream, 4u};
    output << source;
    output.sync();

    stream.position = 0ul;
    JSONStruct dest = {};
    terse::JSONInputArchive<TStream> input{&stream};
    input >> dest;
    ASSERT_TRUE(input.isOk());

    ASSERT_TRUE(dest == source);
}

}  // namespace

TEST(StreamTraitsTest, ByteCountStreamRoundTripsThroughTheBinaryArchives) {
    roundTripThroughBinaryArchives<ByteCountStream>();
}

TEST(StreamTraitsTest, ByteCountStreamRoundTripsThroughTheJSONArchives) {
    roundTripThroughJSONArchives<ByteCountStream>();
}

TEST(StreamTraitsTest, VerdictStreamRoundTripsThroughTheBinaryArchives) {
    roundTripThroughBinaryArchives<VerdictStream>();
}

TEST(StreamTraitsTest, VerdictStreamRoundTripsThroughTheJSONArchives) {
    roundTripThroughJSONArchives<VerdictStream>();
}
