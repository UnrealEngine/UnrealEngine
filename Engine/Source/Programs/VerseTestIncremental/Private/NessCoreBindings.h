// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// Ness names of the core types that cannot be reflected with NESS_REFLECT_STRUCT. Their hand-written bindings are
// in NessBlob.cpp, registered with NESS_BLOB_BIND_CUSTOM_STRUCT. Everything else should go through reflection.

#include "IO/IoHash.h"
#include "NessBindTraits.h"
#include "NessIndexCpp.h"

#include "uLang/Common/Text/UTF8String.h"

namespace Ness
{
template <> struct TTypename<FIoHash> { inline static constexpr std::string_view DeclName = "IoHash"; };
template <> struct TOccupancyOf<FIoHash> : FRequireAll {};

template <> struct TTypename<uLang::CUTF8String> { inline static constexpr std::string_view DeclName = "ULangString"; };
template <> struct TOccupancyOf<uLang::CUTF8String> : FRequireAll {};
} // namespace Ness
