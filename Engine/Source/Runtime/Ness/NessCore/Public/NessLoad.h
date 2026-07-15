// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessRead.h"
#include "Containers/ArrayView.h"
#include "Memory/MemoryFwd.h"
#include "Templates/UniquePtr.h"

#define UE_API NESSCORE_API

namespace UE::Ness 
{
	
class FCustomBindings;
class FSchemaBindings;
struct FLoadBatch;

struct FLoadBatchDeleter
{
	UE_API void operator()(FLoadBatch* Ptr) const;
};
using FLoadBatchPtr = TUniquePtr<FLoadBatch, FLoadBatchDeleter>;


[[nodiscard]] UE_API FLoadBatchPtr	CreateLoadPlans(FSchemaBatchId BatchId,const FCustomBindings& Customs, const FSchemaBindings& Schemas, TConstArrayView<FStructId> RuntimeIds, ESchemaFormat Format);
UE_API void							UpdateLoadPlans(FLoadBatch& Batch, const FCustomBindings& Customs, const FSchemaBindings& Schemas, TConstArrayView<FStructId> RuntimeIds);
UE_API bool							HasLoadPlan(FStructSchemaId LoadId, const FLoadBatch& Batch);
UE_API void							LoadStruct(void* Dst, FByteReader Src, FStructSchemaId LoadId, const FLoadBatch& Batch);
UE_API void							ConstructAndLoadStruct(void* Dst, FByteReader Src, FStructSchemaId LoadId, const FLoadBatch& Batch);

} // namespace UE::Ness

#undef UE_API
