// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dna3/Defs.h"
#include "dna3/Types.h"
#include "dna3/types/Aliases.h"

#include <arrayview/ArrayView.h>

namespace dna3 {

// Byte order of a blob relative to the asking host. The wire format is
// single-byte-order: every load path rejects a Foreign blob, which
// `swapByteOrder` converts.
enum class ByteOrder {
    Native,
    Foreign,
    Invalid,  // neither BOM spelling - truncated, or not a DNA3 blob
};

// Reads only the header's BOM, so it is safe on a blob no load path would
// accept.
DNA3API ByteOrder detectByteOrder(av::ConstArrayView<char> bytes);

// Rewrite a copy of `bytes` into the opposite byte order, recomputing both
// content hashes so the result passes ValidationTier::Hash; `bytes` is
// never modified and nothing is written on failure. The conversion is its
// own inverse for blobs whose unit interiors pass
// ValidationTier::UnitLayout (every legitimate save); a crafted
// self-aliasing interior converts safely but not invertibly - gate first
// when the round trip matters on untrusted bytes.
//
// A Unit no schema of the swap declares whose entry carries
// n2io::flags::Derived, of a type the base schema does not declare
// Required, is evicted: left out of the output, which is that much
// shorter, and every Unit a schema of the swap declares Derived with it.
// Any other undeclared Unit refuses the swap, none evicted. A declared
// Unit is Derived by its declaration alone: a bit its entry carries
// against it is swapped with the entry, never read.
//
// Result::data = bytes written. Failures:
//   InvalidHeader   - no readable BOM, or not this build's DNA3
//   CorruptManifest - the IndexTable failed a structural gate
//   UnknownUnit     - a Unit this build's schema does not know and the
//                     swap does not evict (a newer blob, or an extension
//                     unit: the author tier's
//                     `ext::swapByteOrder<TSchemas...>` composes the
//                     schemas that declare it)
//   CorruptUnit     - a Unit's internal offsets escaped its own byte range
//   NullArgument    - `output` is null
DNA3API Result swapByteOrder(av::ConstArrayView<char> bytes, BoundedIOStream* output, MemoryResource* memRes = nullptr);

// In-place, no copies. Statuses as above; Result::data = the bytes the
// swapped image takes from `bytes.data()`, the rest zeroed. On failure the
// buffer holds PARTIALLY CONVERTED GARBAGE - callers that must keep the
// input use the copying form. `bytes.data()` must be aligned for any
// fundamental type (a heap allocation qualifies); misaligned fails as
// InvalidHeader.
DNA3API Result swapByteOrder(av::ArrayView<char> bytes);

}  // namespace dna3
