// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsBind.h"

namespace PlainProps 
{

union FDiffMetadata
{
	FOptionalEnumId			Leaf;
	FRangeBinding			Range;
	FStructId				Struct;
};

// Currently lacking range indices
struct FDiffNode
{
	FMemberBindType			Type;
	FOptionalMemberId		Name;
	FDiffMetadata			Meta;
	const void*				A;
	const void*				B;
};

struct FDiffPath : public TArray<FDiffNode, TInlineAllocator<16>> {};

struct FDiffContext
{
	const FDeclarations&	Types;
	const FSchemaBindings&	Schemas;
	const FCustomBindings&	Customs;
	FDiffPath				Out;
};

[[nodiscard]] PLAINPROPS_API bool DiffStructs(FStructId BindId, const void* A, const void* B, FDiffContext& Ctx);

////////////////////////////////////////////////////////////////////////////////

struct FReadDiffNode
{
	FMemberType				Type;
	FOptionalStructSchemaId	Struct;
	FOptionalMemberId		Name;
	uint64					RangeIdx = ~0u; 
};

struct FReadDiffPath : public TArray<FReadDiffNode, TInlineAllocator<16>> {};

bool PLAINPROPS_API DiffStruct(FStructView A, FStructView B, FReadDiffPath& Out);
bool PLAINPROPS_API DiffSchemas(FReadBatchId A, FReadBatchId B);

} // namespace PlainProps
