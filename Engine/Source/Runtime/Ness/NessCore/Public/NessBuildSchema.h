// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBuild.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/PagedArray.h"
#include "Containers/Set.h"

#define UE_API NESSCORE_API

namespace Ness
{

struct FDeepMemberType;
struct FEnumSchemaBuilder;
struct FStructSchemaBuilder;

struct FBuiltStructSchema
{
	FType								Type;
	FStructId							Id;
	FOptionalStructId					Super;
	bool								bDense = false;
	uint16								Version = 0;
	TArray<FMemberId>					MemberNames;
	TArray<const FDeepMemberType*>		MemberDeepTypes; // Innermost struct ids are FDeclId for ESchemaFormat::StableNames and FBindId otherwise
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
	
	FDeepMemberType								LowerInnermostId(FDeepMemberType Type) const;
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
