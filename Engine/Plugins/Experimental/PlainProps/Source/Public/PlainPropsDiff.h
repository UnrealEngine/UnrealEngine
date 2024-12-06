// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsBind.h"

namespace PlainProps 
{

union FDiffMetadata
{
	FOptionalEnumSchemaId	Leaf;
	FRangeBinding			Range;
	FStructSchemaId			Struct;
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

[[nodiscard]] PLAINPROPS_API bool DiffStructs(FStructSchemaId BindId, const void* A, const void* B, FDiffContext& Ctx);

} // namespace PlainProps