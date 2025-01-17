// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PlainPropsBuild.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/PagedArray.h"
#include "Containers/Set.h"

namespace PlainProps
{

struct FMemberSchema;
struct FEnumSchemaBuilder;
struct FStructSchemaBuilder;

struct FBuiltStructSchema
{
	FTypeId							Type;
	FStructSchemaId					Id;
	FOptionalStructSchemaId			Super;
	bool							bDense = false;
	TArray<FMemberId>				MemberNames;
	TArray<const FMemberSchema*>	MemberSchemas;
};

struct FBuiltEnumSchema
{
	FTypeId							Type;
	FEnumSchemaId					Id;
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
	using FStructDeclarations = TConstArrayView<TUniquePtr<FStructDeclaration>>;
	using FEnumDeclarations = TConstArrayView<TUniquePtr<FEnumDeclaration>>;

	PLAINPROPS_API FSchemasBuilder(const FDeclarations& Types, const FIds& InIds, const IStructBindIds& InBindIds, FScratchAllocator& InScratch, ESchemaFormat InFormat);
	PLAINPROPS_API FSchemasBuilder(FStructDeclarations InStructs, FEnumDeclarations InEnums, const FIds& InIds, const IStructBindIds& BindIds, FScratchAllocator& Scratch, ESchemaFormat InFormat);
	PLAINPROPS_API ~FSchemasBuilder();

	PLAINPROPS_API FEnumSchemaBuilder&			NoteEnum(FEnumSchemaId Id);
	PLAINPROPS_API FStructSchemaBuilder&		NoteStruct(FStructSchemaId BindId);
	PLAINPROPS_API void							NoteStructAndMembers(FStructSchemaId BindId, const FBuiltStruct& Struct);
	PLAINPROPS_API FBuiltSchemas				Build();
	
	FScratchAllocator&							GetScratch() const { return Scratch; }
	const FIds&									GetIds() const { return Ids; }
	FDebugIds									GetDebug() const { return Debug; }

private:
	FStructDeclarations							DeclaredStructs;
	FEnumDeclarations							DeclaredEnums;
	TSet<FStructSchemaId>						StructIndices;
	TSet<FEnumSchemaId>							EnumIndices;
	const FIds&									Ids;
	const IStructBindIds&						BindIds;
	ESchemaFormat								Format;
	TPagedArray<FStructSchemaBuilder, 4096>		Structs;		// TPagedArray for stable references
	TPagedArray<FEnumSchemaBuilder, 4096>		Enums;			// TPagedArray for stable references
	FScratchAllocator&							Scratch;
	FDebugIds									Debug;
	bool										bBuilt = false;

	void										NoteInheritanceChains();
};

// Extract runtime ids to side-channel for loading to avoid reindexing with IndexRuntimeIds()
[[nodiscard]] PLAINPROPS_API TArray<FStructSchemaId> ExtractRuntimeIds(const FBuiltSchemas& In);

} // namespace PlainProps
