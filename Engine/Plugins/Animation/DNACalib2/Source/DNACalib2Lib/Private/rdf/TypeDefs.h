// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/types/Aliases.h"

#include <pma/PolyAllocator.h>
#include <pma/TypeDefs.h>
#include <pma/resources/AlignedMemoryResource.h>
#include <pma/resources/DefaultMemoryResource.h>
#include <status/Provider.h>
#include <terse/archives/binary/InputArchive.h>
#include <terse/archives/binary/OutputArchive.h>
#include <terse/archives/json/InputArchive.h>
#include <terse/archives/json/OutputArchive.h>
#include <terse/types/DynArray.h>
#include <trio/utils/StreamScope.h>

namespace rdf {

using namespace pma;

template<typename T>
using DynArray = terse::DynArray<T, PolyAllocator<T>>;

}  // namespace rdf
