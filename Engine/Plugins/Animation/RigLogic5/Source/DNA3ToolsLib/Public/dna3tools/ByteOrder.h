// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <dna3tools/Defs.h>

#include <dna3/Types.h>
#include <dna3/types/Aliases.h>

#include <arrayview/ArrayView.h>

#include <pma/MemoryResource.h>
#include <pma/ScopedPtr.h>

#include <trio/streams/MemoryStream.h>

namespace dna3tools {

// dna3::swapByteOrder (dna3/ByteOrder.h) over the DNA3 schema composed with
// the conversion extension's units: a blob the converters wrote swaps whole
// where the base form alone refuses a unit of theirs as UnknownUnit.
// Statuses as the base form's, a null `output` refused NullArgument ahead of
// any other verdict, and CorruptUnit, nothing written, for a blob with a
// partition the conversion's gate refuses, one holding a conversion unit,
// judged on the side in this host's byte order: a native blob itself,
// ahead of the swap, and what a foreign one swaps to, behind it - so a blob
// both refuse answers CorruptUnit native and the swap's own status foreign.
// The blob may sit at any address.
DNA3TOOLS_API dna3::Result swapDNA3ByteOrder(av::ConstArrayView<char> bytes,
                                             dna3::BoundedIOStream* output,
                                             pma::MemoryResource* memRes = nullptr);

// The same into an owning stream: the swapped blob, open and positioned at
// 0, or null on any failure.
DNA3TOOLS_API pma::ScopedPtr<trio::MemoryStream> swapDNA3ByteOrder(av::ConstArrayView<char> bytes,
                                                                   pma::MemoryResource* memRes = nullptr);

}  // namespace dna3tools
