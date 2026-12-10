// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessSchemaTypes.h"
#include "Memory/MemoryFwd.h"

#define UE_API NESSCORE_API

namespace Ness
{

struct FEnumSchema;
struct FSchemaBatch;

// @param Schemas must outlive read batch
UE_API const FSchemaBatch*		ValidateSchemas(FMemoryView Schemas);
UE_API FSchemaBatchId			MountReadSchemas(const FSchemaBatch* Schemas);
UE_API const FSchemaBatch*		UnmountReadSchemas(FSchemaBatchId Batch);

UE_INTERNAL UE_API uint32		NumMountedReadSchemas();

UE_API uint32					NumStructSchemas(FSchemaBatchId Batch);
UE_API const FStructSchema&		ResolveStructSchema(FSchemaBatchId Batch, FStructSchemaId Id);
UE_API const FEnumSchema&		ResolveEnumSchema(FSchemaBatchId Batch, FEnumSchemaId Id);
UE_API FNestedScope				ResolveUntranslatedNestedScope(FSchemaBatchId Batch, FNestedScopeId Id);
UE_API FParametricTypeView		ResolveUntranslatedParametricType(FSchemaBatchId Batch, FParametricTypeId Id);

//////////////////////////////////////////////////////////////////////////

// Serialized id resolver
class FBatchIds : public FIdsBase
{
public:
	using FIdsBase::Resolve;
	using FIdsBase::AppendString;

	UE_API FBatchIds(FSchemaBatchId Batch);

	UE_API virtual uint32	NumEnums() const;
	UE_API virtual uint32	NumStructs() const;
	UE_API virtual FType	Resolve(FEnumSchemaId Id) const;
	UE_API virtual FType	Resolve(FStructSchemaId Id) const;

	UE_API virtual void		AppendString(FUtf8Builder& Out, FEnumSchemaId Enum) const;
	UE_API virtual void		AppendString(FUtf8Builder& Out, FStructSchemaId Struct) const;

	const FSchemaBatch& GetSchemas() const { return Schemas; } 
	FSchemaBatchId GetBatchId() const { return BatchId; } 
protected:
	const FSchemaBatch& Schemas;
	FSchemaBatchId BatchId;
};

// Serialized id resolver for ESchemaFormat::InMemoryNames
class FMemoryBatchIds final : public FBatchIds
{
public:
	using FBatchIds::Resolve;
	using FBatchIds::AppendString;

	FMemoryBatchIds(FSchemaBatchId Batch, const FIdsBase& InNames) : FBatchIds(Batch), Names(InNames) {}

	virtual uint32				NumNames() const override						{ return Names.NumNames(); }
	virtual uint32				NumNestedScopes() const override				{ return Names.NumNestedScopes(); }
	virtual uint32				NumParametricTypes() const override				{ return Names.NumParametricTypes(); }
	virtual FNestedScope		Resolve(FNestedScopeId Id) const override		{ return Names.Resolve(Id); }
	virtual FParametricTypeView	Resolve(FParametricTypeId Id) const override	{ return Names.Resolve(Id); }

	virtual void				AppendString(FUtf8Builder& Out, FNameId Name) const override { Names.AppendString(Out, Name); }

private:
	const FIdsBase& Names;
};

// Serialized id resolver for ESchemaFormat::StableNames
class FStableBatchIds : public FBatchIds
{
public:
	using FBatchIds::FBatchIds;
	using FBatchIds::Resolve;

	UE_API virtual uint32				NumNestedScopes() const override final;
	UE_API virtual uint32				NumParametricTypes() const override final;
	UE_API virtual FNestedScope			Resolve(FNestedScopeId Id) const override final;
	UE_API virtual FParametricTypeView	Resolve(FParametricTypeId Id) const override final;
};

} // namespace Ness

#undef UE_API
