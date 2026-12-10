// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NessMount.h"
#include "NessInternalRead.h"
#include "NessVisualize.h"

#include <atomic>

namespace Ness
{

const FStructSchema& FStructSchemaHandle::Resolve() const
{
	return ResolveStructSchema(Batch, Id);
}

const FStructSchema& FOptionalStructSchemaHandle::Resolve() const
{
	return ResolveStructSchema(Batch, Id.Get());
}

//////////////////////////////////////////////////////////////////////////

void FSchemaBatch::ValidateBounds(uint64 NumBytes) const
{
	static constexpr uint64 Alignment = FMath::Max(alignof(FStructSchema), alignof(FEnumSchema));
	check(IsAligned(this, Alignment));
	check(sizeof(FSchemaBatch) + NumSchemas * sizeof(uint32) <= NestedScopesOffset);
	check(NestedScopesOffset + NumNestedScopes * sizeof(FNestedScope) + NumParametricTypes * sizeof(FParametricType) <= NumBytes);

	for (uint32 SchemaOffset : GetSchemaOffsets())
	{
		check(SchemaOffset < NestedScopesOffset);
		check(IsAligned(SchemaOffset, Alignment));
	}
		
	uint32 NumParameters = 0;
	for (FParametricType ParametricType : GetParametricTypes())
	{
		check(ParametricType.Parameters.Idx == NumParameters);
		check(ParametricType.Parameters.NumParameters > 0);
		NumParameters += ParametricType.Parameters.NumParameters;
	}

	const void* ExpectedEnd = GetFirstParameter() + NumParameters;
	const void* ActualEnd = reinterpret_cast<const uint8*>(this) + NumBytes;
	check(ExpectedEnd == ActualEnd);
}

//////////////////////////////////////////////////////////////////////////

class FReadSchemaRegistry
{
	static constexpr uint32 Capacity = 1 << 16;
	std::atomic<const FSchemaBatch*> Slots[Capacity]{};
	std::atomic<uint32> Counter{};
	std::atomic<uint32> NumMounted{};

public:
	FReadSchemaRegistry()
	{
		DbgVis::AssignReadSchemasDebuggingState(reinterpret_cast<DbgVis::FSchemaBatch**>(Slots));
	}

	FSchemaBatchId Mount(const FSchemaBatch* Batch)
	{
		const uint32 Count = Counter.fetch_add(1, std::memory_order_relaxed);
		for (uint32 BaseIdx = 0; BaseIdx < FReadSchemaRegistry::Capacity; ++BaseIdx)
		{
			uint32 Idx = (Count + BaseIdx) % FReadSchemaRegistry::Capacity;
			const FSchemaBatch* Null = nullptr;
			if (Slots[Idx].load(std::memory_order_relaxed) == nullptr &&
				Slots[Idx].compare_exchange_strong(Null, Batch, std::memory_order_acq_rel))
			{
				NumMounted.fetch_add(1, std::memory_order_acq_rel);

				FSchemaBatchId Out;
				Out.Idx = static_cast<uint16>(Idx);
				return Out;
			}
		}

		checkf(false, TEXT("Exceeded fixed limit of 65536 simulatenous read batches"));
		while (true);
	}

	const FSchemaBatch* Unmount(FSchemaBatchId Id)
	{
		const FSchemaBatch* Batch = &Get(Id);
		verify(Slots[Id.Idx].compare_exchange_strong(Batch, nullptr, std::memory_order_acq_rel));
		NumMounted.fetch_sub(1, std::memory_order_release);
		return Batch;
	}

	uint32 GetNumMounted() const { return NumMounted.load(std::memory_order_acquire); }

	const FSchemaBatch& Get(FSchemaBatchId Id) const
	{
		const FSchemaBatch* Batch = Slots[Id.Idx].load(std::memory_order_relaxed);
		check(Batch);
		return *Batch;
	}
};
static FReadSchemaRegistry GReadSchemas;

const FSchemaBatch*	ValidateSchemas(FMemoryView Schemas)
{
	const FSchemaBatch* Batch = reinterpret_cast<const FSchemaBatch*>(Schemas.GetData());
	Batch->ValidateBounds(Schemas.GetSize());
	return Batch;
}

FSchemaBatchId MountReadSchemas(const FSchemaBatch* Batch)
{
	return GReadSchemas.Mount(Batch);
}

const FSchemaBatch* UnmountReadSchemas(FSchemaBatchId Id)
{
	return GReadSchemas.Unmount(Id);
}

uint32 NumMountedReadSchemas()
{
	return GReadSchemas.GetNumMounted();
}

uint32 NumStructSchemas(FSchemaBatchId Batch)
{
	return GReadSchemas.Get(Batch).NumStructSchemas;
}

const FSchemaBatch& GetReadSchemas(FSchemaBatchId Batch)
{
	return GReadSchemas.Get(Batch);
}

const FStructSchema& ResolveStructSchema(FSchemaBatchId Batch, FStructSchemaId Schema)
{
	return ResolveStructSchema(GReadSchemas.Get(Batch), Schema);
}

const FEnumSchema& ResolveEnumSchema(FSchemaBatchId Batch, FEnumSchemaId Schema)
{
	return ResolveEnumSchema(GReadSchemas.Get(Batch), Schema);
}

FNestedScope ResolveUntranslatedNestedScope(FSchemaBatchId Batch, FNestedScopeId Id)
{
	return ResolveNestedScope(GReadSchemas.Get(Batch), Id);
}

FParametricTypeView ResolveUntranslatedParametricType(FSchemaBatchId Batch, FParametricTypeId Id)
{
	return ResolveParametricType(GReadSchemas.Get(Batch), Id);
}

//////////////////////////////////////////////////////////////////////////

FBatchIds::FBatchIds(FSchemaBatchId Batch) : Schemas(GReadSchemas.Get(Batch)), BatchId(Batch) {}
uint32 FBatchIds::NumEnums() const { return Schemas.NumSchemas - Schemas.NumStructSchemas; }
uint32 FBatchIds::NumStructs() const { return Schemas.NumStructSchemas; }
FType FBatchIds::Resolve(FEnumSchemaId Id) const { return ResolveEnumSchema(Schemas, Id).Type; }
FType FBatchIds::Resolve(FStructSchemaId Id) const	{ return ResolveStructSchema(Schemas, Id).Type; }

uint32 FStableBatchIds::NumNestedScopes() const { return Schemas.NumNestedScopes; }
uint32 FStableBatchIds::NumParametricTypes() const { return Schemas.NumParametricTypes; }
FNestedScope FStableBatchIds::Resolve(FNestedScopeId Id) const { return ResolveNestedScope(Schemas, Id); }
FParametricTypeView FStableBatchIds::Resolve(FParametricTypeId Id) const { return ResolveParametricType(Schemas, Id); }

} // namespace Ness
