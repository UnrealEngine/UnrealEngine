// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessRead.h"
#include "Containers/ArrayView.h"
#include "Memory/MemoryFwd.h"
#include "Templates/UniquePtr.h"

#define UE_API NESSCORE_API

namespace Ness 
{
	
struct FBindings;
struct FLoadBatch;

struct FLoadBatchDeleter
{
	UE_API void operator()(FLoadBatch* Ptr) const;
};
using FLoadBatchPtr = TUniquePtr<FLoadBatch, FLoadBatchDeleter>;


[[nodiscard]] UE_API FLoadBatchPtr	CreateLoadPlans(FSchemaBatchId BatchId, const FBindings& Bindings, TConstArrayView<FStructId> RuntimeIds, ESchemaFormat Format);
UE_API void							UpdateLoadPlans(FLoadBatch& Batch, const FBindings& Bindings, TConstArrayView<FStructId> RuntimeIds);
UE_API bool							HasLoadPlan(FStructSchemaId LoadId, const FLoadBatch& Batch);
UE_API void							LoadStruct(void* Dst, FByteReader Src, FStructSchemaId LoadId, const FLoadBatch& Batch);
UE_API void							ConstructAndLoadStruct(void* Dst, FByteReader Src, FStructSchemaId LoadId, const FLoadBatch& Batch);

} // namespace Ness

#undef UE_API
