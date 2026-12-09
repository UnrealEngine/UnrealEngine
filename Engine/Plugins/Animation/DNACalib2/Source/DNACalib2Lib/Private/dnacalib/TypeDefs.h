// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/types/Aliases.h"

#include <pma/PolyAllocator.h>
#include <pma/TypeDefs.h>
#include <pma/resources/AlignedMemoryResource.h>
#include <pma/resources/ArenaMemoryResource.h>
#include <pma/resources/DefaultMemoryResource.h>
#include <pma/utils/ManagedInstance.h>
#include <rdf/Expression.h>
#include <status/Provider.h>
#include <tdm/TDM.h>
#include <terse/archives/binary/InputArchive.h>
#include <terse/archives/binary/OutputArchive.h>
#include <terse/types/Blob.h>
#include <terse/types/DynArray.h>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <deque>
#include <queue>
#include <stack>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace dnac2 {

using namespace pma;
using namespace rdf;
using namespace tdm;

template<typename T>
using AlignedAllocator = PolyAllocator<T, 64ul, AlignedMemoryResource>;

template<typename T>
using Blob = terse::Blob<T, PolyAllocator<T>>;

template<typename T>
using DynArray = terse::DynArray<T, PolyAllocator<T>>;

template<typename T>
using AlignedDynArray = terse::DynArray<T, AlignedAllocator<T>>;

using rdf::DeformationType;
using rdf::ExpressionType;

template<typename T>
using Deque = std::deque<T, PolyAllocator<T>>;

template<typename T>
using Queue = std::queue<T, Deque<T>>;

}  // namespace dnac2
