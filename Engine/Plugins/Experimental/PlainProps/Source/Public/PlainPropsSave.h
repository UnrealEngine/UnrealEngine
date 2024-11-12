// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsTypes.h"

namespace PlainProps 
{

struct FBuiltRange;
struct FBuiltStruct;
class FCustomBindings;
class FDeclarations;
struct IDefaultStructs;
struct ILeafRangeBinding;
struct FRangeMemberBinding;
class FSchemaBindings;
class FScratchAllocator;

struct FSaveContext
{
	const FDeclarations&		Declarations;
	const FSchemaBindings&		Schemas;
	FCustomBindings&			Customs;
	FScratchAllocator&			Scratch;
	IDefaultStructs*			Defaults = nullptr;
};

template<typename Runtime>
FSaveContext MakeSaveContext(FScratchAllocator& Scratch, IDefaultStructs* Defaults)
{
	return { Runtime::GetTypes(), Runtime::GetSchemas(), Runtime::GetCustoms(), Scratch, Defaults };
}

////////////////////////////////////////////////////////////////////////////////////////////////

[[nodiscard]] PLAINPROPS_API FBuiltStruct*	SaveStruct(const void* Struct, FStructSchemaId BindId, const FSaveContext& Context);
[[nodiscard]] PLAINPROPS_API FBuiltStruct*	SaveStructDelta(const void* Struct, const void* Default, FStructSchemaId BindId, const FSaveContext& Context);
[[nodiscard]] PLAINPROPS_API FBuiltStruct*	SaveStructDeltaIfDiff(const void* Struct, const void* Default, FStructSchemaId BindId, const FSaveContext& Context);
[[nodiscard]] PLAINPROPS_API FBuiltRange*	SaveRange(const void* Range, FRangeMemberBinding Member, const FSaveContext& Ctx);
[[nodiscard]] PLAINPROPS_API FBuiltRange*	SaveLeafRange(const void* Range, const ILeafRangeBinding& Binding, FUnpackedLeafType Leaf, const FSaveContext& Ctx);

} // namespace PlainProps