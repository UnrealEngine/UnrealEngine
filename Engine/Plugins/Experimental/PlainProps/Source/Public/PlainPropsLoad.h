// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsRead.h"
#include "Containers/ArrayView.h"
#include "Memory/MemoryFwd.h"
#include "Templates/UniquePtr.h"

namespace PlainProps 
{
	
class FCustomBindings;
class FDeclarations;
class FSchemaBindings;
struct FLoadBatch;

struct FLoadBatchDeleter 
{
	PLAINPROPS_API void operator()(FLoadBatch* Ptr) const;
};
using FLoadBatchPtr = TUniquePtr<FLoadBatch, FLoadBatchDeleter>;

template<class Runtime>
[[nodiscard]] FLoadBatchPtr					CreateLoadPlans(FReadBatchId ReadId, TConstArrayView<FStructSchemaId> RuntimeIds)
{
	return CreateLoadPlans(ReadId, Runtime::GetTypes(), Runtime::GetCustoms(), Runtime::GetSchemas(), RuntimeIds);
}


[[nodiscard]] PLAINPROPS_API FLoadBatchPtr	CreateLoadPlans(FReadBatchId ReadId, const FDeclarations& Declarations, const FCustomBindings& Customs, const FSchemaBindings& Schemas, TConstArrayView<FStructSchemaId> RuntimeIds);
PLAINPROPS_API void							LoadStruct(void* Dst, FByteReader Src, FStructSchemaId Id, const FLoadBatch& Batch);
PLAINPROPS_API void							ConstructAndLoadStruct(void* Dst, FByteReader Src, FStructSchemaId LoadId, const FLoadBatch& Batch);

} // namespace PlainProps