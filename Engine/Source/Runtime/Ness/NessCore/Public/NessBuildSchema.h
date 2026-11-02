// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NessBuild.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/PagedArray.h"
#include "Containers/Set.h"

#define UE_API NESSCORE_API

namespace Ness
{

struct FMemberDeclaration;
struct FEnumSchemaBuilder;
struct FStructSchemaBuilder;

struct FBuiltStructSchema
{
	FType								Type;
	FStructId							Id;
	FOptionalStructId					Super;
	bool								bDense = false;
	TArray<FMemberId>					MemberNames;
	TArray<const FMemberDeclaration*>	MemberDeclarations;
};

struct FBuiltEnumSchema
{
	FType							Type;
	FEnumId							Id;
	EEnumMode						Mode = EEnumMode::Flat;
	ELeafWidth						Width = ELeafWidth::B8;
	TArray<FNameId>					Names;
	TArray<uint64>					Constants;
};

struct FBuiltSchemas
{
	TArray<FBuiltStructSchema>		Structs; // Same size as number of declared structs
	TArray<FBuiltEnumSchema>		Enums; // Same size as number of declared enums
};

class FSchemasBuilder
{
public:

	UE_API FSchemasBuilder(const FRuntimeIds& Names, const IDeclarations& Types, FScratchAllocator& InScratch, ESchemaFormat InFormat);
	UE_API ~FSchemasBuilder();

	UE_API FEnumSchemaBuilder&					NoteEnum(FEnumId Id);
	UE_API FStructSchemaBuilder&				NoteStruct(FStructId Id);
	UE_API void									NoteStructAndMembers(FStructId Id, const FBuiltStruct& Struct);
	UE_API FBuiltSchemas						Build();
	
	FScratchAllocator&							GetScratch() const { return Scratch; }
	const FRuntimeIds&							GetIds() const { return Ids; }
	FDebugIds									GetDebug() const { return Debug; }

private:
	const IDeclarations&						Declarations;
	TSet<FStructId>								StructIndices;
	TSet<FEnumId>								EnumIndices;
	const FRuntimeIds&							Ids;
	ESchemaFormat								Format;
	TPagedArray<FStructSchemaBuilder, 4096>		Structs;		// TPagedArray for stable references
	TPagedArray<FEnumSchemaBuilder, 4096>		Enums;			// TPagedArray for stable references
	FScratchAllocator&							Scratch;
	FDebugIds									Debug;
	bool										bBuilt = false;

	void										NoteInheritanceChains();
};

// Extract runtime ids to side-channel for loading to avoid reindexing with IndexRuntimeIds()
[[nodiscard]] UE_API TArray<FStructId> ExtractRuntimeIds(const FBuiltSchemas& In);

} // namespace Ness

#undef UE_API
