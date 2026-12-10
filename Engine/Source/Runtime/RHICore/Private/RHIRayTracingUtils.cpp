// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIRayTracingUtils.h"

namespace UE::RHICore
{
	static uint64 MakeListenerCookie(uint32 RecordIndex, uint32 DependencyIndex)
	{
		return (uint64(RecordIndex) << 32) | DependencyIndex;
	}

	FPersistentSBTRecordCache::FPersistentSBTRecordCache(uint32 InNumRecords, FGetUniformBufferNotifier InGetUniformBufferNotifier, FGetGeometryNotifier InGetGeometryNotifier)
		: GetUniformBufferNotifier(InGetUniformBufferNotifier)
		, GetGeometryNotifier(InGetGeometryNotifier)
	{
		Records.SetNum(InNumRecords);
		StaleBits.Init(false, InNumRecords);
#if DO_CHECK
		UniqueRecordBits.Init(false, InNumRecords);
#endif // DO_CHECK
	}

	FPersistentSBTRecordCache::~FPersistentSBTRecordCache()
	{
		for (int32 RecordIndex = 0; RecordIndex < Records.Num(); ++RecordIndex)
		{
			Reset(RecordIndex);
		}
	}

	bool FPersistentSBTRecordCache::ShouldWrite(const FRayTracingLocalShaderBindings& Binding, const FRHIRayTracingPipelineState* Pipeline)
	{
		checkf(Binding.RecordIndex < (uint32)Records.Num(), TEXT("SBT record %u is out of range (%d records)."), Binding.RecordIndex, Records.Num());

		if (Binding.BindingType == ERayTracingLocalShaderBindingType::Validation)
		{
			Validate(Binding.RecordIndex, Binding, Pipeline);
			return false;
		}

		FRecord& Record = Records[Binding.RecordIndex];
		if (Binding.BindingType == ERayTracingLocalShaderBindingType::Persistent)
		{
			Record.WrittenVersion = GetDependencyVersion(Binding.Geometry, MakeArrayView(Binding.UniformBuffers, Binding.NumUniformBuffers));
		}
		else if (Record.State == EState::Persistent)
		{
			Record.OverrideVersion = GetDependencyVersion(Record.Geometry, MakeArrayView(Record.GetUniformBuffers(), Record.NumUniformBuffers));
		}
		return true;
	}

	void FPersistentSBTRecordCache::CheckRecordsUnique(TConstArrayView<FRayTracingLocalShaderBindings> Bindings)
	{
#if DO_CHECK
		for (const FRayTracingLocalShaderBindings& Binding : Bindings)
		{
			checkf(Binding.RecordIndex < (uint32)Records.Num(), TEXT("SBT record %u is out of range (%d records)."), Binding.RecordIndex, Records.Num());
			checkf(!UniqueRecordBits[Binding.RecordIndex], TEXT("SBT record %u appears twice in one binding call, so two workers would write it at once."), Binding.RecordIndex);
			UniqueRecordBits[Binding.RecordIndex] = true;
		}
		for (const FRayTracingLocalShaderBindings& Binding : Bindings)
		{
			UniqueRecordBits[Binding.RecordIndex] = false;
		}
#endif // DO_CHECK
	}

	void FPersistentSBTRecordCache::Update(TConstArrayView<FRayTracingLocalShaderBindings> Bindings, FRHIRayTracingPipelineState* Pipeline)
	{
		for (const FRayTracingLocalShaderBindings& Binding : Bindings)
		{
			FRecord& Record = Records[Binding.RecordIndex];
			switch (Binding.BindingType)
			{
			case ERayTracingLocalShaderBindingType::Clear:
				Reset(Binding.RecordIndex);
				break;
			case ERayTracingLocalShaderBindingType::Persistent:
				checkf(Record.State != EState::Persistent, TEXT("SBT record %u was set persistently twice without a Clear in between."), Binding.RecordIndex);
				Store(Binding.RecordIndex, Binding, Pipeline);
				break;
			case ERayTracingLocalShaderBindingType::Transient:
				if (Record.State == EState::Persistent)
				{
					Record.bOverridden = true;
				}
				else
				{
					Record.State = EState::Transient;
				}
				break;
			default:
				break;
			}
		}
	}

	void FPersistentSBTRecordCache::TakeStaleBindings(TArray<FStaleBatch>& OutBatches)
	{
		UE::TUniqueLock<UE::FMutex> AccessScope = FRHIBindingInvalidationNotifier::GetListenerAccessScope();
		for (uint32 RecordIndex : StaleRecords)
		{
			if (!StaleBits[RecordIndex])
			{
				continue;
			}
			StaleBits[RecordIndex] = false;

			// A transient fallback written over the record after the change already used the current resources
			const FRecord& Record = Records[RecordIndex];
			if (Record.bOverridden && GetDependencyVersion(Record.Geometry, MakeArrayView(Record.GetUniformBuffers(), Record.NumUniformBuffers)) == Record.OverrideVersion)
			{
				continue;
			}

			FStaleBatch* Batch = OutBatches.FindByPredicate([&Record](const FStaleBatch& Candidate) { return Candidate.Pipeline == Record.Pipeline; });
			if (!Batch)
			{
				Batch = &OutBatches.AddDefaulted_GetRef();
				Batch->Pipeline = Record.Pipeline;
			}

			FRayTracingLocalShaderBindings& Binding = Batch->Bindings.AddDefaulted_GetRef();
			Binding.BindingType = ERayTracingLocalShaderBindingType::Persistent;
			// A swapped geometry can have fewer segments. Bind no geometry for those records until the renderer clears them.
			const bool bSegmentValid = Record.Geometry && Record.SegmentIndex < (uint32)Record.Geometry->GetInitializer().Segments.Num();
			Binding.Geometry = bSegmentValid ? Record.Geometry : nullptr;
			Binding.SegmentIndex = Record.SegmentIndex;
			Binding.RecordIndex = RecordIndex;
			Binding.ShaderIndexInPipeline = Record.ShaderIndexInPipeline;
			Binding.UserData = Record.UserData;
			Binding.NumUniformBuffers = Record.NumUniformBuffers;
			Binding.LooseParameterDataSize = Record.LooseParameterDataSize;
			Binding.UniformBuffers = Record.GetUniformBuffers();
			Binding.LooseParameterData = Record.LooseParameterDataSize ? Record.GetLooseParameterData() : nullptr;
		}
		StaleRecords.Reset();
		NumStaleRecords.store(0, std::memory_order_release);
	}

	void FPersistentSBTRecordCache::Store(uint32 RecordIndex, const FRayTracingLocalShaderBindings& Binding, FRHIRayTracingPipelineState* Pipeline)
	{
		// Take the new references before Reset drops the old ones, which can be the same objects
		if (Pipeline != nullptr) // Inline-only tables bind geometry without a pipeline
		{
			Pipeline->AddRef();
		}
		if (Binding.Geometry != nullptr)
		{
			Binding.Geometry->AddRef();
		}
		for (uint32 Index = 0; Index < Binding.NumUniformBuffers; ++Index)
		{
			if (Binding.UniformBuffers[Index] != nullptr)
			{
				Binding.UniformBuffers[Index]->AddRef();
			}
		}

		if (Records[RecordIndex].State == EState::Persistent)
		{
			const uint32 WrittenVersion = Records[RecordIndex].WrittenVersion;
			Reset(RecordIndex);
			Records[RecordIndex].WrittenVersion = WrittenVersion;
		}

		FRecord& Record = Records[RecordIndex];
		Record.Pipeline = Pipeline;
		Record.Geometry = Binding.Geometry;
		Record.SegmentIndex = Binding.SegmentIndex;
		Record.ShaderIndexInPipeline = Binding.ShaderIndexInPipeline;
		Record.UserData = Binding.UserData;
		Record.NumUniformBuffers = Binding.NumUniformBuffers;
		Record.LooseParameterDataSize = Binding.LooseParameterDataSize;
		Record.State = EState::Persistent;
		Record.bOverridden = false;

		const uint64 NumUniformBuffers = Binding.NumUniformBuffers;
		const uint64 DataSize = (sizeof(FRHIUniformBuffer*) + sizeof(uint32)) * NumUniformBuffers + Binding.LooseParameterDataSize;
		Record.Data = (uint8*)FMemory::Malloc(DataSize, alignof(FRHIUniformBuffer*));
		if (NumUniformBuffers)
		{
			FMemory::Memcpy(Record.GetUniformBuffers(), Binding.UniformBuffers, sizeof(FRHIUniformBuffer*) * NumUniformBuffers);
		}
		if (Binding.LooseParameterDataSize)
		{
			FMemory::Memcpy(Record.GetLooseParameterData(), Binding.LooseParameterData, Binding.LooseParameterDataSize);
		}

		uint32* ListenerIndices = Record.GetUniformBufferListenerIndices();
		UE::TUniqueLock<UE::FMutex> AccessScope = FRHIBindingInvalidationNotifier::GetListenerAccessScope();
		for (uint32 Index = 0; Index < NumUniformBuffers; ++Index)
		{
			ListenerIndices[Index] = INDEX_NONE;
			if (FRHIUniformBuffer* UniformBuffer = Binding.UniformBuffers[Index])
			{
				AddDependency(GetUniformBufferNotifier(UniformBuffer), RecordIndex, Index);
			}
		}

		if (Record.Geometry)
		{
			AddDependency(GetGeometryNotifier(Record.Geometry), RecordIndex, NumUniformBuffers);
		}

		// If a dependency changed between the RHI's write and the registration above, its notification missed this record
		if (GetDependencyVersion(Binding.Geometry, MakeArrayView(Binding.UniformBuffers, Binding.NumUniformBuffers)) != Record.WrittenVersion)
		{
			MarkStale(RecordIndex);
		}
	}

	uint32 FPersistentSBTRecordCache::GetDependencyVersion(const FRHIRayTracingGeometry* Geometry, TConstArrayView<FRHIUniformBuffer*> UniformBuffers) const
	{
		uint32 Version = Geometry ? GetGeometryNotifier(Geometry).GetVersion() : 0;
		for (FRHIUniformBuffer* UniformBuffer : UniformBuffers)
		{
			if (UniformBuffer)
			{
				Version += GetUniformBufferNotifier(UniformBuffer).GetVersion();
			}
		}
		return Version;
	}

	void FPersistentSBTRecordCache::Reset(uint32 RecordIndex)
	{
		FRecord& Record = Records[RecordIndex];
		if (Record.State == EState::Persistent)
		{
			FRHIUniformBuffer** UniformBuffers = Record.GetUniformBuffers();
			{
				const uint32* ListenerIndices = Record.GetUniformBufferListenerIndices();
				UE::TUniqueLock<UE::FMutex> AccessScope = FRHIBindingInvalidationNotifier::GetListenerAccessScope();
				for (uint32 Index = 0; Index < Record.NumUniformBuffers; ++Index)
				{
					if (UniformBuffers[Index])
					{
						GetUniformBufferNotifier(UniformBuffers[Index]).Remove(ListenerIndices[Index]);
					}
				}
				if (Record.Geometry)
				{
					GetGeometryNotifier(Record.Geometry).Remove(Record.GeometryListenerIndex);
				}
				StaleBits[RecordIndex] = false;
			}

			// Release only after unregistering, so a resource destroyed here has no listeners left
			for (uint32 Index = 0; Index < Record.NumUniformBuffers; ++Index)
			{
				if (UniformBuffers[Index])
				{
					UniformBuffers[Index]->Release();
				}
			}
			if (Record.Geometry)
			{
				Record.Geometry->Release();
			}
			if (Record.Pipeline != nullptr)
			{
				Record.Pipeline->Release();
			}
			FMemory::Free(Record.Data);
		}
		Record = FRecord();
	}

	void FPersistentSBTRecordCache::AddDependency(FRHIBindingInvalidationNotifier& Notifier, uint32 RecordIndex, uint32 DependencyIndex)
	{
		Records[RecordIndex].GetListenerIndex(DependencyIndex) = Notifier.Add(*this, MakeListenerCookie(RecordIndex, DependencyIndex));
	}

	void FPersistentSBTRecordCache::OnBindingsInvalidated(uint64 Cookie)
	{
		MarkStale(uint32(Cookie >> 32));
	}

	void FPersistentSBTRecordCache::OnListenerIndexMoved(uint64 Cookie, uint32 NewIndex)
	{
		Records[uint32(Cookie >> 32)].GetListenerIndex(uint32(Cookie)) = NewIndex;
	}

	void FPersistentSBTRecordCache::MarkStale(uint32 RecordIndex)
	{
		if (!StaleBits[RecordIndex])
		{
			StaleBits[RecordIndex] = true;
			StaleRecords.Add(RecordIndex);
			NumStaleRecords.store(StaleRecords.Num(), std::memory_order_release);
		}
	}

	void FPersistentSBTRecordCache::Validate(uint32 RecordIndex, const FRayTracingLocalShaderBindings& Binding, const FRHIRayTracingPipelineState* Pipeline) const
	{
#if DO_CHECK
		const FRecord& Record = Records[RecordIndex];
		checkf(Record.State == EState::Persistent, TEXT("Validation binding for SBT record %u, which isn't persistent (missing persistent binding or early Clear?)."), RecordIndex);

		// Records keep their old pipeline across RTPSO changes, so only compare shader indices when the pipeline is the same
		const bool bMatch = (Record.Pipeline != Pipeline || Record.ShaderIndexInPipeline == Binding.ShaderIndexInPipeline)
			&& Record.Geometry == Binding.Geometry
			&& Record.SegmentIndex == Binding.SegmentIndex
			&& Record.UserData == Binding.UserData
			&& Record.NumUniformBuffers == Binding.NumUniformBuffers
			&& Record.LooseParameterDataSize == Binding.LooseParameterDataSize
			&& (Record.NumUniformBuffers == 0 || FMemory::Memcmp(Record.GetUniformBuffers(), Binding.UniformBuffers, sizeof(FRHIUniformBuffer*) * Record.NumUniformBuffers) == 0)
			&& (Record.LooseParameterDataSize == 0 || FMemory::Memcmp(Record.GetLooseParameterData(), Binding.LooseParameterData, Record.LooseParameterDataSize) == 0);
		ensureMsgf(bMatch, TEXT("Persistent SBT record %u doesn't match its validation binding (inputs changed without marking the record dirty?)."), RecordIndex);
#endif // DO_CHECK
	}

	FPersistentSBTDeltaTracker::FPersistentSBTDeltaTracker(uint32 InNumSlots)
		: NumSlots(InNumSlots)
		, NumWords(FMath::DivideAndRoundUp(InNumSlots, 64u))
		, Changed(MakeUnique<std::atomic<uint64>[]>(NumWords))
		, CurrentTransient(MakeUnique<std::atomic<uint64>[]>(NumWords))
	{
		PreviousTransient.Init(0, NumWords);
	}

	uint32 FPersistentSBTDeltaTracker::AddBuffer()
	{
		BufferDirty.AddDefaulted();
		InvalidateBuffer(BufferDirty.Num() - 1);
		return BufferDirty.Num() - 1;
	}

	void FPersistentSBTDeltaTracker::InvalidateBuffer(uint32 BufferIndex)
	{
		TArray<uint64>& Dirty = BufferDirty[BufferIndex];
		Dirty.Init(~0ull, NumWords);
		if (NumWords && (NumSlots & 63))
		{
			Dirty.Last() = (1ull << (NumSlots & 63)) - 1;
		}
	}

	void FPersistentSBTDeltaTracker::PublishChanges()
	{
		if (!bAnyChanged.exchange(false, std::memory_order_relaxed))
		{
			return;
		}

		for (uint32 Word = 0; Word < NumWords; ++Word)
		{
			if (const uint64 Bits = Changed[Word].exchange(0, std::memory_order_relaxed))
			{
				for (TArray<uint64>& Dirty : BufferDirty)
				{
					Dirty[Word] |= Bits;
				}
			}
		}
	}
}
