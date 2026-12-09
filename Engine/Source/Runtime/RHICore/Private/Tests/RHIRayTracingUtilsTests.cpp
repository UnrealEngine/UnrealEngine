// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIRayTracingUtils.h"
#include "RHIUniformBufferLayoutInitializer.h"
#include "Async/Async.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::RHICore::PersistentSBT::Tests
{
	using UE::RHICore::FPersistentSBTRecordCache;

	struct FPersistentSBTTestUniformBuffer final : FRHIUniformBuffer
	{
		FRHIBindingInvalidationNotifier Notifier;
		explicit FPersistentSBTTestUniformBuffer(const FRHIUniformBufferLayout* InLayout) : FRHIUniformBuffer(InLayout) {}
	};

	struct FPersistentSBTTestGeometry final : FRHIRayTracingGeometry
	{
		mutable FRHIBindingInvalidationNotifier Notifier;
		explicit FPersistentSBTTestGeometry(int32 NumSegments) { Initializer.Segments.SetNum(NumSegments); }
		void SetNumSegments(int32 NumSegments) { Initializer.Segments.SetNum(NumSegments); }

		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		virtual FRayTracingAccelerationStructureAddress GetAccelerationStructureAddress(uint64 GPUIndex) const override { return 0; }
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
	};

	struct FPersistentSBTTestPipeline final : FRHIRayTracingPipelineState
	{
		FPersistentSBTTestPipeline() : FRHIRayTracingPipelineState(FRayTracingPipelineStateInitializer()) {}
	};

	static FRHIBindingInvalidationNotifier& GetUniformBufferNotifier(FRHIUniformBuffer* UniformBuffer)
	{
		return static_cast<FPersistentSBTTestUniformBuffer*>(UniformBuffer)->Notifier;
	}

	static FRHIBindingInvalidationNotifier& GetGeometryNotifier(const FRHIRayTracingGeometry* Geometry)
	{
		return static_cast<const FPersistentSBTTestGeometry*>(Geometry)->Notifier;
	}

	struct FPersistentSBTTestFixture
	{
		TRefCountPtr<FRHIUniformBufferLayout> Layout = new FRHIUniformBufferLayout(FRHIUniformBufferLayoutInitializer(TEXT("PersistentSBTTest"), 16));
		TRefCountPtr<FPersistentSBTTestUniformBuffer> A = new FPersistentSBTTestUniformBuffer(Layout);
		TRefCountPtr<FPersistentSBTTestUniformBuffer> B = new FPersistentSBTTestUniformBuffer(Layout);
		TRefCountPtr<FPersistentSBTTestGeometry> Geometry = new FPersistentSBTTestGeometry(4);
		TRefCountPtr<FPersistentSBTTestPipeline> Pipeline = new FPersistentSBTTestPipeline();
		TRefCountPtr<FPersistentSBTTestPipeline> FallbackPipeline = new FPersistentSBTTestPipeline();
		FPersistentSBTRecordCache Cache{ 16, &GetUniformBufferNotifier, &GetGeometryNotifier };
	};

	// Uniform buffer arrays must outlive the bindings that point at them, so callers pass storage in.
	static FRayTracingLocalShaderBindings MakePersistentSBTBinding(ERayTracingLocalShaderBindingType Type, uint32 RecordIndex, const FRHIRayTracingGeometry* Geometry, uint32 SegmentIndex, TArrayView<FRHIUniformBuffer*> UniformBuffers, TArrayView<uint8> LooseData = {})
	{
		FRayTracingLocalShaderBindings Binding;
		Binding.BindingType = Type;
		Binding.RecordIndex = RecordIndex;
		Binding.Geometry = Geometry;
		Binding.SegmentIndex = SegmentIndex;
		Binding.ShaderIndexInPipeline = RecordIndex + 100;
		Binding.UserData = RecordIndex + 200;
		Binding.NumUniformBuffers = (uint16)UniformBuffers.Num();
		Binding.UniformBuffers = UniformBuffers.GetData();
		Binding.LooseParameterDataSize = (uint16)LooseData.Num();
		Binding.LooseParameterData = LooseData.GetData();
		return Binding;
	}

	// Same sequence an RHI runs: CheckRecordsUnique, ShouldWrite per written binding on workers, then Update for the batch.
	static void WritePersistentSBTBindings(FPersistentSBTRecordCache& Cache, TConstArrayView<FRayTracingLocalShaderBindings> Bindings, FRHIRayTracingPipelineState* Pipeline)
	{
		Cache.CheckRecordsUnique(Bindings);
		for (const FRayTracingLocalShaderBindings& Binding : Bindings)
		{
			if (Binding.BindingType != ERayTracingLocalShaderBindingType::Clear)
			{
				Cache.ShouldWrite(Binding, Pipeline);
			}
		}
		Cache.Update(Bindings, Pipeline);
	}

	static void ClearPersistentSBTRecord(FPersistentSBTRecordCache& Cache, uint32 RecordIndex)
	{
		FRayTracingLocalShaderBindings Binding;
		Binding.BindingType = ERayTracingLocalShaderBindingType::Clear;
		Binding.RecordIndex = RecordIndex;
		WritePersistentSBTBindings(Cache, MakeArrayView(&Binding, 1), nullptr);
	}

	static TArray<uint32> TakeStaleRecordIndices(FPersistentSBTRecordCache& Cache)
	{
		TArray<FPersistentSBTRecordCache::FStaleBatch> Batches;
		Cache.TakeStaleBindings(Batches);
		TArray<uint32> Result;
		for (const FPersistentSBTRecordCache::FStaleBatch& Batch : Batches)
		{
			for (const FRayTracingLocalShaderBindings& Binding : Batch.Bindings)
			{
				Result.Add(Binding.RecordIndex);
			}
		}
		Result.Sort();
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIPersistentSBTRebindTest, "System.RHI.PersistentSBT.Rebind",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIPersistentSBTRebindTest::RunTest(const FString&)
{
	using namespace UE::RHICore::PersistentSBT::Tests;

	FPersistentSBTTestFixture F;
	const uint32 BaseRefs = F.A->GetRefCount();
	FRHIUniformBuffer* UniformBuffers[] = { F.A, F.B };
	uint8 LooseData[] = { 1, 2, 3, 4, 5 };
	const FRayTracingLocalShaderBindings Binding = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 3, F.Geometry, 1, UniformBuffers, LooseData);
	WritePersistentSBTBindings(F.Cache, MakeArrayView(&Binding, 1), F.Pipeline);

	TestEqual(TEXT("A uniform buffer is referenced while persistent"), F.A->GetRefCount(), BaseRefs + 1);
	TestEqual(TEXT("The geometry is referenced while persistent"), F.Geometry->GetRefCount(), BaseRefs + 1);
	TestEqual(TEXT("The pipeline is referenced while persistent"), F.Pipeline->GetRefCount(), BaseRefs + 1);
	TestFalse(TEXT("Nothing is stale right after the write"), F.Cache.HasStaleRecords());

	// The RHI's binding arrays are transient, so the cache must keep its own copy
	UniformBuffers[0] = UniformBuffers[1] = nullptr;
	FMemory::Memzero(LooseData);
	const uint8 ExpectedLooseData[] = { 1, 2, 3, 4, 5 };

	F.B->Notifier.Notify();
	TArray<FPersistentSBTRecordCache::FStaleBatch> Batches;
	F.Cache.TakeStaleBindings(Batches);
	if (TestEqual(TEXT("One batch"), Batches.Num(), 1) && TestEqual(TEXT("One binding"), Batches[0].Bindings.Num(), 1))
	{
		const FRayTracingLocalShaderBindings& Rebind = Batches[0].Bindings[0];
		TestTrue(TEXT("Batch pipeline"), Batches[0].Pipeline == F.Pipeline);
		TestTrue(TEXT("Rebinds are persistent"), Rebind.BindingType == ERayTracingLocalShaderBindingType::Persistent);
		TestEqual(TEXT("Record"), Rebind.RecordIndex, 3u);
		TestTrue(TEXT("Geometry"), Rebind.Geometry == F.Geometry);
		TestEqual(TEXT("Segment"), Rebind.SegmentIndex, 1u);
		TestEqual(TEXT("Shader index"), Rebind.ShaderIndexInPipeline, Binding.ShaderIndexInPipeline);
		TestEqual(TEXT("User data"), Rebind.UserData, Binding.UserData);
		TestTrue(TEXT("Uniform buffers"), Rebind.NumUniformBuffers == 2 && Rebind.UniformBuffers[0] == F.A && Rebind.UniformBuffers[1] == F.B);
		TestTrue(TEXT("Loose data"), Rebind.LooseParameterDataSize == sizeof(ExpectedLooseData) && FMemory::Memcmp(Rebind.LooseParameterData, ExpectedLooseData, sizeof(ExpectedLooseData)) == 0);
		F.Cache.ShouldWrite(Rebind, F.Pipeline); // The RHI writes rebinds without Update
	}
	UniformBuffers[0] = F.A;
	UniformBuffers[1] = F.B;
	TestEqual(TEXT("A second take is empty"), TakeStaleRecordIndices(F.Cache).Num(), 0);

	F.Geometry->Notifier.Notify();
	TestTrue(TEXT("A geometry update marks the record stale"), TakeStaleRecordIndices(F.Cache) == TArray<uint32>{ 3 });

	F.A->Notifier.Notify();
	ClearPersistentSBTRecord(F.Cache, 3);
	TestEqual(TEXT("Clear drops a pending rebind"), TakeStaleRecordIndices(F.Cache).Num(), 0);
	TestEqual(TEXT("Clear releases the uniform buffer"), F.A->GetRefCount(), BaseRefs);
	TestEqual(TEXT("Clear releases the geometry"), F.Geometry->GetRefCount(), BaseRefs);
	TestEqual(TEXT("Clear releases the pipeline"), F.Pipeline->GetRefCount(), BaseRefs);
	F.A->Notifier.Notify();
	TestFalse(TEXT("Clear unregisters the record"), F.Cache.HasStaleRecords());

	// Clear leaves the record in the stale list, so a record stored again and notified is listed twice
	WritePersistentSBTBindings(F.Cache, MakeArrayView(&Binding, 1), F.Pipeline);
	F.A->Notifier.Notify();
	ClearPersistentSBTRecord(F.Cache, 3);
	WritePersistentSBTBindings(F.Cache, MakeArrayView(&Binding, 1), F.Pipeline);
	F.A->Notifier.Notify();
	TestTrue(TEXT("A record stored again is rebound once"), TakeStaleRecordIndices(F.Cache) == TArray<uint32>{ 3 });
	ClearPersistentSBTRecord(F.Cache, 3);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIPersistentSBTRegistrationRaceTest, "System.RHI.PersistentSBT.RegistrationRace",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIPersistentSBTRegistrationRaceTest::RunTest(const FString&)
{
	using namespace UE::RHICore::PersistentSBT::Tests;

	FPersistentSBTTestFixture F;
	FRHIUniformBuffer* UniformBuffers[] = { F.A };
	const FRayTracingLocalShaderBindings Before = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 0, nullptr, 0, UniformBuffers);
	const FRayTracingLocalShaderBindings Between = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 1, F.Geometry, 0, UniformBuffers);

	F.A->Notifier.Notify();
	F.Cache.ShouldWrite(Before, F.Pipeline);
	F.Cache.Update(MakeArrayView(&Before, 1), F.Pipeline);
	TestFalse(TEXT("An update before the write is already in the record"), F.Cache.HasStaleRecords());

	F.Cache.ShouldWrite(Between, F.Pipeline);
	F.Geometry->Notifier.Notify(); // Lands after the RHI read the geometry but before the record is registered
	F.Cache.Update(MakeArrayView(&Between, 1), F.Pipeline);
	TestTrue(TEXT("An update between the write and the registration still rebinds"), TakeStaleRecordIndices(F.Cache) == TArray<uint32>{ 1 });

	ClearPersistentSBTRecord(F.Cache, 0);
	ClearPersistentSBTRecord(F.Cache, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIPersistentSBTSharedListenersTest, "System.RHI.PersistentSBT.SharedListeners",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIPersistentSBTSharedListenersTest::RunTest(const FString&)
{
	using namespace UE::RHICore::PersistentSBT::Tests;

	FPersistentSBTTestFixture F;
	const uint32 BaseRefs = F.A->GetRefCount();
	FRHIUniformBuffer* Twice[] = { F.A, F.A };
	FRHIUniformBuffer* Once[] = { F.A, nullptr };
	const FRayTracingLocalShaderBindings Bindings[] =
	{
		MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 0, F.Geometry, 0, Twice),
		MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 1, F.Geometry, 1, Once),
		MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 2, nullptr, 0, Once),
	};
	WritePersistentSBTBindings(F.Cache, Bindings, F.Pipeline);
	TestEqual(TEXT("Each slot holds a reference"), F.A->GetRefCount(), BaseRefs + 4);

	F.A->Notifier.Notify();
	TestTrue(TEXT("A record registered twice is rebound once"), TakeStaleRecordIndices(F.Cache) == TArray<uint32>{ 0, 1, 2 });

	// Removing record 0's two registrations moves the later ones down the notifier's list
	ClearPersistentSBTRecord(F.Cache, 0);
	F.A->Notifier.Notify();
	TestTrue(TEXT("The remaining registrations still reach their records"), TakeStaleRecordIndices(F.Cache) == TArray<uint32>{ 1, 2 });

	ClearPersistentSBTRecord(F.Cache, 1);
	F.A->Notifier.Notify();
	F.Geometry->Notifier.Notify();
	TestTrue(TEXT("Only the remaining record goes stale"), TakeStaleRecordIndices(F.Cache) == TArray<uint32>{ 2 });

	ClearPersistentSBTRecord(F.Cache, 2);

	// Removing the first of these two registrations moves the second, so Reset must read its index after that move
	const FRayTracingLocalShaderBindings SelfMove = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 3, nullptr, 0, Twice);
	WritePersistentSBTBindings(F.Cache, MakeArrayView(&SelfMove, 1), F.Pipeline);
	ClearPersistentSBTRecord(F.Cache, 3);
	TestEqual(TEXT("Every reference is released"), F.A->GetRefCount(), BaseRefs);
	TestEqual(TEXT("The geometry is released"), F.Geometry->GetRefCount(), BaseRefs);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIPersistentSBTTransientOverrideTest, "System.RHI.PersistentSBT.TransientOverride",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIPersistentSBTTransientOverrideTest::RunTest(const FString&)
{
	using namespace UE::RHICore::PersistentSBT::Tests;

	FPersistentSBTTestFixture F;
	const uint32 BaseRefs = F.A->GetRefCount();
	FRHIUniformBuffer* UniformBuffers[] = { F.A };
	const FRayTracingLocalShaderBindings Persistent = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 5, F.Geometry, 0, UniformBuffers);
	const FRayTracingLocalShaderBindings Fallback = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Transient, 5, F.Geometry, 0, UniformBuffers);
	WritePersistentSBTBindings(F.Cache, MakeArrayView(&Persistent, 1), F.Pipeline);

	F.A->Notifier.Notify();
	WritePersistentSBTBindings(F.Cache, MakeArrayView(&Fallback, 1), F.FallbackPipeline);
	TestEqual(TEXT("A fallback written after the update already used the current resources"), TakeStaleRecordIndices(F.Cache).Num(), 0);
	TestEqual(TEXT("The fallback pipeline isn't referenced"), F.FallbackPipeline->GetRefCount(), BaseRefs);
	TestEqual(TEXT("The persistent references are kept"), F.A->GetRefCount(), BaseRefs + 1);

	F.A->Notifier.Notify();
	TArray<FPersistentSBTRecordCache::FStaleBatch> Batches;
	F.Cache.TakeStaleBindings(Batches);
	if (TestTrue(TEXT("An update after the fallback rebinds the persistent inputs"), Batches.Num() == 1 && Batches[0].Pipeline == F.Pipeline && Batches[0].Bindings.Num() == 1))
	{
		F.Cache.ShouldWrite(Batches[0].Bindings[0], F.Pipeline);
		F.A->Notifier.Notify();
		TestTrue(TEXT("A rebound record that was overridden goes stale again"), TakeStaleRecordIndices(F.Cache) == TArray<uint32>{ 5 });
	}

	ClearPersistentSBTRecord(F.Cache, 5);
	const FRayTracingLocalShaderBindings Transient = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Transient, 6, F.Geometry, 0, UniformBuffers);
	WritePersistentSBTBindings(F.Cache, MakeArrayView(&Transient, 1), F.Pipeline);
	F.A->Notifier.Notify();
	TestFalse(TEXT("Transient records aren't tracked"), F.Cache.HasStaleRecords());
	TestEqual(TEXT("Transient records hold no references"), F.A->GetRefCount(), BaseRefs);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIPersistentSBTBatchingTest, "System.RHI.PersistentSBT.Batching",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIPersistentSBTBatchingTest::RunTest(const FString&)
{
	using namespace UE::RHICore::PersistentSBT::Tests;

	FPersistentSBTTestFixture F;
	FRHIUniformBuffer* UniformBuffers[] = { F.A };
	const FRayTracingLocalShaderBindings First[] =
	{
		MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 0, F.Geometry, 1, UniformBuffers),
		MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 1, F.Geometry, 3, UniformBuffers),
	};
	const FRayTracingLocalShaderBindings Second = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 2, F.Geometry, 0, UniformBuffers);
	const FRayTracingLocalShaderBindings InlineOnly = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 3, F.Geometry, 2, {});
	WritePersistentSBTBindings(F.Cache, First, F.Pipeline);
	WritePersistentSBTBindings(F.Cache, MakeArrayView(&Second, 1), F.FallbackPipeline);
	WritePersistentSBTBindings(F.Cache, MakeArrayView(&InlineOnly, 1), nullptr);

	// A geometry rebuilt with fewer segments must not be bound past its end
	F.Geometry->SetNumSegments(2);
	F.Geometry->Notifier.Notify();
	TArray<FPersistentSBTRecordCache::FStaleBatch> Batches;
	F.Cache.TakeStaleBindings(Batches);
	// Three batches with every record under its own pipeline means each pipeline, including none, has exactly one batch
	const FRHIRayTracingPipelineState* ExpectedPipelines[] = { F.Pipeline, F.Pipeline, F.FallbackPipeline, nullptr };
	TestEqual(TEXT("Batches"), Batches.Num(), 3);
	TArray<uint32> RecordIndices;
	for (const FPersistentSBTRecordCache::FStaleBatch& Batch : Batches)
	{
		for (const FRayTracingLocalShaderBindings& Rebind : Batch.Bindings)
		{
			RecordIndices.Add(Rebind.RecordIndex);
			TestTrue(TEXT("Records are batched under their pipeline"), Rebind.RecordIndex < 4 && Batch.Pipeline == ExpectedPipelines[Rebind.RecordIndex]);
			const bool bSegmentValid = Rebind.SegmentIndex < 2;
			TestTrue(TEXT("Segments past the end bind no geometry"), (Rebind.Geometry == F.Geometry) == bSegmentValid);
		}
	}
	RecordIndices.Sort();
	TestTrue(TEXT("Every record is rebound once"), RecordIndices == TArray<uint32>{ 0, 1, 2, 3 });

	for (uint32 RecordIndex = 0; RecordIndex < 4; ++RecordIndex)
	{
		ClearPersistentSBTRecord(F.Cache, RecordIndex);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIPersistentSBTValidationTest, "System.RHI.PersistentSBT.Validation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIPersistentSBTValidationTest::RunTest(const FString&)
{
	using namespace UE::RHICore::PersistentSBT::Tests;

	const uint32 BaseRefs = 1;
	TRefCountPtr<FPersistentSBTTestUniformBuffer> A;
	TRefCountPtr<FPersistentSBTTestGeometry> Geometry;
	TRefCountPtr<FPersistentSBTTestPipeline> Pipeline;
	{
		FPersistentSBTTestFixture F;
		A = F.A;
		Geometry = F.Geometry;
		Pipeline = F.Pipeline;
		FRHIUniformBuffer* UniformBuffers[] = { F.A };
		uint8 LooseData[] = { 7, 8 };
		FRayTracingLocalShaderBindings Binding = MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 4, F.Geometry, 2, UniformBuffers, LooseData);
		WritePersistentSBTBindings(F.Cache, MakeArrayView(&Binding, 1), F.Pipeline);

		Binding.BindingType = ERayTracingLocalShaderBindingType::Validation;
		TestFalse(TEXT("Validation bindings are never written"), F.Cache.ShouldWrite(Binding, F.Pipeline));
		F.Cache.Update(MakeArrayView(&Binding, 1), F.Pipeline);

		// Records keep their pipeline across RTPSO changes, where the same hit group can have another index. A mismatch fails the test through the ensure, unless it already fired this session.
		Binding.ShaderIndexInPipeline += 1;
		TestFalse(TEXT("Validation against a newer pipeline"), F.Cache.ShouldWrite(Binding, F.FallbackPipeline));
		TestEqual(TEXT("Validation bindings don't change references"), F.A->GetRefCount(), BaseRefs + 2);
	}
	TestEqual(TEXT("Destroying the cache releases the uniform buffer"), A->GetRefCount(), BaseRefs);
	TestEqual(TEXT("Destroying the cache releases the geometry"), Geometry->GetRefCount(), BaseRefs);
	TestEqual(TEXT("Destroying the cache releases the pipeline"), Pipeline->GetRefCount(), BaseRefs);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIPersistentSBTConcurrentNotifyTest, "System.RHI.PersistentSBT.ConcurrentNotify",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIPersistentSBTConcurrentNotifyTest::RunTest(const FString&)
{
	using namespace UE::RHICore::PersistentSBT::Tests;

	// Without multithreading Async runs the notifier loop inline, and it never sees bStop
	if (!FPlatformProcess::SupportsMultithreading())
	{
		AddInfo(TEXT("Skipped: needs multithreading."));
		return true;
	}

	FPersistentSBTTestFixture F;
	const uint32 BaseRefs = F.A->GetRefCount();
	FRHIUniformBuffer* UniformBuffers[] = { F.A, F.B };
	const FRayTracingLocalShaderBindings Bindings[] =
	{
		MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 0, F.Geometry, 0, UniformBuffers),
		MakePersistentSBTBinding(ERayTracingLocalShaderBindingType::Persistent, 1, F.Geometry, 1, UniformBuffers),
	};

	// Notify takes the listener lock and calls into the cache while Store and Reset hold it and call into the notifiers
	std::atomic<bool> bStarted = false;
	std::atomic<bool> bStop = false;
	TFuture<void> Notifier = Async(EAsyncExecution::Thread, [&F, &bStarted, &bStop]
	{
		bStarted = true;
		while (!bStop.load(std::memory_order_relaxed))
		{
			F.A->Notifier.Notify();
			F.Geometry->Notifier.Notify();
		}
	});

	while (!bStarted)
	{
		FPlatformProcess::Yield();
	}

	TArray<FPersistentSBTRecordCache::FStaleBatch> Batches;
	for (int32 Iteration = 0; Iteration < 2000; ++Iteration)
	{
		WritePersistentSBTBindings(F.Cache, Bindings, F.Pipeline);
		Batches.Reset();
		F.Cache.TakeStaleBindings(Batches);
		ClearPersistentSBTRecord(F.Cache, 0);
		ClearPersistentSBTRecord(F.Cache, 1);
	}

	WritePersistentSBTBindings(F.Cache, Bindings, F.Pipeline);
	bStop = true;
	Notifier.Wait();
	TakeStaleRecordIndices(F.Cache);
	F.B->Notifier.Notify();
	TestTrue(TEXT("A notification after the last write rebinds both records"), TakeStaleRecordIndices(F.Cache) == TArray<uint32>{ 0, 1 });

	ClearPersistentSBTRecord(F.Cache, 0);
	ClearPersistentSBTRecord(F.Cache, 1);
	TestEqual(TEXT("Every uniform buffer reference is released"), F.A->GetRefCount(), BaseRefs);
	TestEqual(TEXT("Every geometry reference is released"), F.Geometry->GetRefCount(), BaseRefs);
	return true;
}

namespace UE::RHICore::PersistentSBT::Tests
{
	using UE::RHICore::FPersistentSBTDeltaTracker;

	// Returns the slots copied into BufferIndex
	static TArray<uint32> CommitPersistentSBTSlots(FPersistentSBTDeltaTracker& Tracker, uint32 BufferIndex, TArray<uint32>& OutExpired)
	{
		OutExpired.Reset();
		TArray<uint32> Copied;
		Tracker.Commit(BufferIndex, [&OutExpired](uint32 Slot) { OutExpired.Add(Slot); }, [&Copied](uint32 Slot) { Copied.Add(Slot); });
		Copied.Sort();
		return Copied;
	}

	static TArray<uint32> UpdatePersistentSBTGpuBuffer(FPersistentSBTDeltaTracker& Tracker, uint32 BufferIndex)
	{
		TArray<uint32> Expired;
		return CommitPersistentSBTSlots(Tracker, BufferIndex, Expired);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIPersistentSBTDeltaTrackerGpuBuffersTest, "System.RHI.PersistentSBT.DeltaTrackerGpuBuffers",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIPersistentSBTDeltaTrackerGpuBuffersTest::RunTest(const FString&)
{
	using namespace UE::RHICore::PersistentSBT::Tests;

	FPersistentSBTDeltaTracker Tracker(70); // Not a multiple of 64
	const uint32 BufferA = Tracker.AddBuffer();
	TestEqual(TEXT("A new GPU buffer needs every slot, and only valid ones"), UpdatePersistentSBTGpuBuffer(Tracker, BufferA).Num(), 70);
	TestEqual(TEXT("An up-to-date GPU buffer needs nothing"), UpdatePersistentSBTGpuBuffer(Tracker, BufferA).Num(), 0);

	Tracker.MarkSlotChanged(3);
	Tracker.MarkSlotChanged(69);
	TestTrue(TEXT("Changes are visible before they are published"), Tracker.HasChanges());
	TestTrue(TEXT("Changed slots, including the partial last word"), UpdatePersistentSBTGpuBuffer(Tracker, BufferA) == TArray<uint32>{ 3, 69 });

	const uint32 BufferB = Tracker.AddBuffer();
	TestEqual(TEXT("A GPU buffer added later needs every slot"), UpdatePersistentSBTGpuBuffer(Tracker, BufferB).Num(), 70);
	Tracker.MarkSlotChanged(10);
	TestTrue(TEXT("A GPU buffer only needs what changed since it was last current"), UpdatePersistentSBTGpuBuffer(Tracker, BufferA) == TArray<uint32>{ 10 });
	TestTrue(TEXT("Publishing for one GPU buffer keeps the change for the other"), UpdatePersistentSBTGpuBuffer(Tracker, BufferB) == TArray<uint32>{ 10 });

	Tracker.InvalidateBuffer(BufferA);
	TestEqual(TEXT("A stale GPU buffer needs every slot, and only valid ones"), UpdatePersistentSBTGpuBuffer(Tracker, BufferA).Num(), 70);
	TestEqual(TEXT("Marking one GPU buffer stale leaves the others current"), UpdatePersistentSBTGpuBuffer(Tracker, BufferB).Num(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRHIPersistentSBTDeltaTrackerExpiryTest, "System.RHI.PersistentSBT.DeltaTrackerExpiry",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FRHIPersistentSBTDeltaTrackerExpiryTest::RunTest(const FString&)
{
	using namespace UE::RHICore::PersistentSBT::Tests;

	FPersistentSBTDeltaTracker Tracker(128);
	const uint32 GpuBuffer = Tracker.AddBuffer();
	UpdatePersistentSBTGpuBuffer(Tracker, GpuBuffer);
	TArray<uint32> Expired;

	Tracker.MarkSlotChangedTransient(5);
	TestTrue(TEXT("A transient write is copied at its commit"), CommitPersistentSBTSlots(Tracker, GpuBuffer, Expired) == TArray<uint32>{ 5 } && Expired.IsEmpty());
	TestTrue(TEXT("The slot waits for a reset although nothing changed since the commit"), !Tracker.HasChanges() && Tracker.NeedsCommit());
	TestTrue(TEXT("Not rewritten by the next commit, the slot is reset and copied again"), CommitPersistentSBTSlots(Tracker, GpuBuffer, Expired) == TArray<uint32>{ 5 } && Expired == TArray<uint32>{ 5 });
	TestFalse(TEXT("Nothing waits for a reset after it"), Tracker.NeedsCommit());
	TestTrue(TEXT("A reset slot doesn't expire twice"), CommitPersistentSBTSlots(Tracker, GpuBuffer, Expired).IsEmpty() && Expired.IsEmpty());

	Tracker.MarkSlotChangedTransient(7);
	CommitPersistentSBTSlots(Tracker, GpuBuffer, Expired);
	Tracker.MarkSlotChangedTransient(7);
	TestTrue(TEXT("A transient slot rewritten every commit never expires"), CommitPersistentSBTSlots(Tracker, GpuBuffer, Expired) == TArray<uint32>{ 7 } && Expired.IsEmpty());

	Tracker.MarkSlotChanged(7);
	CommitPersistentSBTSlots(Tracker, GpuBuffer, Expired);
	TestTrue(TEXT("A persistent write ends the transient lifetime"), Expired.IsEmpty());
	TestTrue(TEXT("A persistent slot never expires"), CommitPersistentSBTSlots(Tracker, GpuBuffer, Expired).IsEmpty() && Expired.IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
