// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// StateStream performance stress benchmarks.
//
// Hidden from the default suite via the "[.]" tag - run explicitly with:
//     StateStreamTests "[Perf]"                              (all scenarios)
//     StateStreamTests "StateStreamPerf::SteadyStateTick"    (one scenario)
//
// Numbers are only meaningful from a Development (or stronger) build; Debug timings are noise.
//
// Each scenario prints aligned rows (min/med/p95/max in ms over the measured frames) so two runs
// can be diffed line by line. The scenarios map to pending design decisions:
//   SteadyStateTick        - per-phase cost vs entity count and dirty ratio (CoW tick sharing?)
//   ScaleAndSeals          - cost and topology footprint at 100k-1M entities, several seals and consumers (delta ticks?)
//   StalledConsumer        - how a consumer that stops collecting fuses the lane for every other one (per-consumer cap?)
//   InterpolationBreakdown - serial interpolation ceiling per component shape (ParallelFor win?)
//   SparseComponent        - does a sparse heavy component pay for crowd size? (transient dense list?)
//   SpawnChurn             - allocation steadiness under churn (tick pool + partition chunk recycling)
//   QueryFilter            - filter DSL evaluation cost at scale

#include "TestHarness.h"
#include "TestCommon/CoreUtilities.h"
#include "StateStreamConsumer.h"
#include "StateStreamManager.h"
#include "StateStreamProducer.h"
#include "EntityStateStream.h"
#include "StateStreamProxyAccess.h"
#include "StateStreamTestTransform.h"
#include "StateStreamTestLane.h"
#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Queue.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformMemory.h"
#include "HAL/Thread.h"
#include "Math/VectorRegister.h"
#include "Math/RandomStream.h"
#include <atomic>
#include <cstdio>

namespace UE::StateStream
{
	/** Perf entity mirroring the production primitive-entity shape */
	struct FPerfEntity
	{
		FPerfEntity() {}
		static inline constexpr const TCHAR* DebugName = TEXT("PerfEntity");
		uint32 EntityIndex = 0;
	};

	/** Interpolated matrix transform - the production transform-component shape (decompose + blend) */
	struct FPerfTransformComponent
	{
		static inline constexpr const TCHAR* DebugName = TEXT("PerfTransform");
		FMatrix Matrix = FMatrix::Identity;
	};

	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FPerfTransformComponent& Out,
		const FPerfTransformComponent& From, const FPerfTransformComponent& To)
	{
		StateStreamInterpolate(Context, Out.Matrix, From.Matrix, To.Matrix);
	}

	/** The same transform as FPerfTransformComponent in the compact blendable form */
	struct FPerfCompactTransformComponent
	{
		static inline constexpr const TCHAR* DebugName = TEXT("PerfCompactTransform");
		FInterpolatedTransform Transform;
	};

	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FPerfCompactTransformComponent& Out,
		const FPerfCompactTransformComponent& From, const FPerfCompactTransformComponent& To)
	{
		StateStreamInterpolate(Context, Out.Transform, From.Transform, To.Transform);
	}

	/** Interpolated bounds - a mid-weight per-member interpolated component */
	struct FPerfBoundsComponent
	{
		static inline constexpr const TCHAR* DebugName = TEXT("PerfBounds");
		FBoxSphereBounds Bounds = FBoxSphereBounds(FVector::ZeroVector, FVector(50.0), 50.0);
	};

	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FPerfBoundsComponent& Out,
		const FPerfBoundsComponent& From, const FPerfBoundsComponent& To)
	{
		StateStreamInterpolate(Context, Out.Bounds, From.Bounds, To.Bounds);
	}

	/** Cheap lerped scalar; distinct Id makes a distinct component type (the "many small components" crowd) */
	template<int32 Id>
	struct TPerfSmallComponent
	{
		static inline constexpr const TCHAR* DebugName = TEXT("PerfSmall");
		float Value = 0.0f;
	};

	template<int32 Id>
	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, TPerfSmallComponent<Id>& Out,
		const TPerfSmallComponent<Id>& From, const TPerfSmallComponent<Id>& To)
	{
		StateStreamInterpolate(Context, Out.Value, From.Value, To.Value);
	}

	/** Bone-array component - the skeletal path (per-element matrix blend behind the TArray overload) */
	struct FPerfBonesComponent
	{
		static inline constexpr const TCHAR* DebugName = TEXT("PerfBones");
		static constexpr bool bKeepsValues = true;
		TArray<FMatrix44f> Bones;
	};

	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FPerfBonesComponent& Out,
		const FPerfBonesComponent& From, const FPerfBonesComponent& To)
	{
		StateStreamInterpolate(Context, Out.Bones, From.Bones, To.Bones);
	}

	/** Bone-array component keeping the production FMatrix44f format and opting into the PRODUCTION
	 *  linear lerp (StateStreamInterpolateLinear in StateStreamMath.h) - the final design: no format
	 *  change, no compose pass, no consumer changes. This is exactly how FSkeletalMeshBoneComponent
	 *  will opt in. */
	struct FPerfBonesLinearComponent
	{
		static inline constexpr const TCHAR* DebugName = TEXT("PerfBonesLinear");
		static constexpr bool bKeepsValues = true;
		TArray<FMatrix44f> Bones;
	};

	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FPerfBonesLinearComponent& Out,
		const FPerfBonesLinearComponent& From, const FPerfBonesLinearComponent& To)
	{
		StateStreamInterpolateLinear(Context, Out.Bones, From.Bones, To.Bones);
	}

	/** Decomposed bone transform - design candidate replacing FMatrix44f bone storage: blends with
	 *  lerp + nlerp (matching FTransform::Blend's FastLerp quality) instead of paying two matrix
	 *  decomposes per bone per render frame, and is 40 bytes instead of 64. */
	struct FPerfBoneTransform
	{
		FQuat4f Rotation = FQuat4f::Identity;
		FVector3f Translation = FVector3f::ZeroVector;
		FVector3f Scale = FVector3f::OneVector;
	};

	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FPerfBoneTransform& Out,
		const FPerfBoneTransform& From, const FPerfBoneTransform& To)
	{
		const float Factor = float(Context.Factor);
		Out.Rotation = FQuat4f::FastLerp(From.Rotation, To.Rotation, Factor).GetNormalized();
		Out.Translation = FMath::Lerp(From.Translation, To.Translation, Factor);
		Out.Scale = FMath::Lerp(From.Scale, To.Scale, Factor);
	}

	/** Bone-array component storing decomposed transforms (design candidate vs FPerfBonesComponent) */
	struct FPerfBonesDecomposedComponent
	{
		static inline constexpr const TCHAR* DebugName = TEXT("PerfBonesDecomposed");
		static constexpr bool bKeepsValues = true;
		TArray<FPerfBoneTransform> Bones;
	};

	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, FPerfBonesDecomposedComponent& Out,
		const FPerfBonesDecomposedComponent& From, const FPerfBonesDecomposedComponent& To)
	{
		StateStreamInterpolate(Context, Out.Bones, From.Bones, To.Bones);
	}

	// Source and tag types for the query scenario
	struct FPerfSourceA {};
	struct FPerfSourceB {};
	struct FPerfHotTag {};

	// More consumer types for the multi-consumer scenarios. Uniquely named: type ids hash the type's spelling.
	struct FPerfThirdConsumerType {};
	struct FPerfFourthConsumerType {};
}

namespace
{
	using namespace UE::StateStream;

	using FPerfHandle = TStateStreamHandle<FPerfEntity>;
	using FSmall0 = TPerfSmallComponent<0>;
	using FSmall1 = TPerfSmallComponent<1>;
	using FSmall2 = TPerfSmallComponent<2>;
	using FSmall3 = TPerfSmallComponent<3>;

	constexpr int32 GWarmupFrames = 8;    // covers the tick-pool warm-up (MaxPooledTicks)
	constexpr int32 GMeasuredFrames = 32;

	/** One single-threaded game->render pipeline over a perf entity stream, with per-call timing.
	 *  Ticks land at Frame*100; mid-frame renders land halfway between the last two ticks (factor 0.5,
	 *  the real blend path) and exact-tick renders land on the newest tick (factor 1, endpoint path). */
	struct FPerfPipeline
	{
		TEntityStateStream<FPerfEntity>* StateStreamPtr = new TEntityStateStream<FPerfEntity>();
		TEntityStateStream<FPerfEntity>& StateStream = *StateStreamPtr;
		TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
		FStateStreamManager& Manager = *ManagerPtr;
		int32 Frame = 0;
		TUniquePtr<FStateStreamConsumer> Consumer;
		TUniquePtr<FStateStreamProducer> Producer;

		/** Consumers of other types reading the same stream, each holding back reclaim like a real one */
		TArray<TUniquePtr<FStateStreamConsumer>> ExtraConsumers;

		FPerfPipeline()
		{
			Manager.RegisterStateStream<FTestProducerType>(StateStreamPtr);
			Producer = MakeUnique<FStateStreamProducer>(ManagerPtr, FTestProducerType());

			// Single-threaded benchmark: the consumer takes delivery at BeginFrame, which here is the
			// same instant the producer closed the tick.
			Consumer = MakeUnique<FStateStreamConsumer>(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
			Consumer->AddStateStream(StateStreamPtr);
		}

		Private::TEntityProducerProxy<FPerfEntity>& Game() { return GetProducerProxy(StateStream); }
		Private::TEntityConsumerProxy<FPerfEntity>& Render() { return GetConsumerProxy(StateStream); }

		double TickTime() const { return double(Frame) * 100.0; }

		double BeginTick() { ++Frame; return Time([this]{ Producer->BeginProducerTick(); }); }
		double EndTick() { return Time([this]{ Producer->EndProducerTick(TickTime()); }); }
		double RenderMid() { return Time([this]{ Consumer->BeginConsumerFrame(TickTime() - 50.0); }); }
		double RenderExact() { return Time([this]{ Consumer->BeginConsumerFrame(TickTime()); }); }
		double GarbageCollect() { return Time([this]{ Consumer->EndConsumerFrame(); }); }
		void Exit() { Producer.Reset(); }

		/** Up to three more consumers, one per remaining consumer type */
		void AddExtraConsumers(const int32 NumExtraConsumers)
		{
			const uint32 ExtraConsumerTypeIds[] = { GetConsumerTypeId<FTestSecondConsumerType>(),
				GetConsumerTypeId<FPerfThirdConsumerType>(), GetConsumerTypeId<FPerfFourthConsumerType>() };
			check(NumExtraConsumers <= UE_ARRAY_COUNT(ExtraConsumerTypeIds));
			for (int32 ExtraIndex = 0; ExtraIndex < NumExtraConsumers; ++ExtraIndex)
			{
				TUniquePtr<FStateStreamConsumer>& ExtraConsumer = ExtraConsumers.Add_GetRef(
					MakeUnique<FStateStreamConsumer>(ManagerPtr, ExtraConsumerTypeIds[ExtraIndex]));
				ExtraConsumer->AddStateStream(StateStreamPtr);
			}
		}

		/** The producer's bookkeeping plus every consumer's */
		FStreamMemoryStats GetMemoryStats()
		{
			FStreamMemoryStats Stats = Game().GetMemoryStats();
			Stats += Render().GetMemoryStats();
			for (const TUniquePtr<FStateStreamConsumer>& ExtraConsumer : ExtraConsumers)
			{
				Stats += GetConsumerProxy(StateStream, ExtraConsumer->GetConsumerTypeId()).GetMemoryStats();
			}
			return Stats;
		}

		/** Close and reopen the tick at the frame's time, like each ENQUEUE_SCENE_UPDATE does mid-frame */
		double Seal() { return Time([this]{ Producer->EndProducerTick(TickTime()); Producer->BeginProducerTick(); }); }

		double RenderMidAll()
		{
			return Time([this]
			{
				Consumer->BeginConsumerFrame(TickTime() - 50.0);
				for (TUniquePtr<FStateStreamConsumer>& ExtraConsumer : ExtraConsumers)
				{
					ExtraConsumer->BeginConsumerFrame(TickTime() - 50.0);
				}
			});
		}

		double GarbageCollectAll()
		{
			return Time([this]
			{
				Consumer->EndConsumerFrame();
				for (TUniquePtr<FStateStreamConsumer>& ExtraConsumer : ExtraConsumers)
				{
					ExtraConsumer->EndConsumerFrame();
				}
			});
		}

		template<typename FunctionType>
		static double Time(FunctionType&& Function)
		{
			const double StartSeconds = FPlatformTime::Seconds();
			Function();
			return FPlatformTime::Seconds() - StartSeconds;
		}
	};

	/** Timing samples for one phase, printed as a single aligned row for run-to-run diffing */
	struct FPhaseSamples
	{
		TArray<double> Seconds;

		void Add(const double InSeconds) { Seconds.Add(InSeconds); }

		void PrintRow(const char* Scenario, const char* Config, const char* Phase)
		{
			Seconds.Sort();
			const int32 Count = Seconds.Num();
			const auto Ms = [this, Count](const int32 SampleIndex)
			{
				return Seconds[FMath::Clamp(SampleIndex, 0, Count - 1)] * 1000.0;
			};
			printf("  %-22s | %-38s | %-16s | min %9.4f | med %9.4f | p95 %9.4f | max %9.4f\n",
				Scenario, Config, Phase, Ms(0), Ms(Count / 2), Ms(Count * 95 / 100), Ms(Count - 1));
		}
	};

	double UsedPhysicalMB()
	{
		return double(FPlatformMemory::GetStats().UsedPhysical) / (1024.0 * 1024.0);
	}

	/** Spawn one entity carrying the primitive-like six-component set */
	FPerfHandle SpawnFullEntity(FPerfPipeline& Pipeline, const double Seed)
	{
		FPerfHandle Handle = Pipeline.Game().AddEntityData(FPerfEntity());
		FPerfTransformComponent Transform;
		Transform.Matrix.M[3][0] = Seed;
		Handle.SetComponentData(MoveTemp(Transform));
		Handle.SetComponentData(FPerfBoundsComponent());
		Handle.SetComponentData(FSmall0());
		Handle.SetComponentData(FSmall1());
		Handle.SetComponentData(FSmall2());
		Handle.SetComponentData(FSmall3());
		return Handle;
	}

	/** Remove every spawned entity in one teardown tick: owning handles must be released before they destruct */
	void ReleaseHandles(FPerfPipeline& Pipeline, TArray<FPerfHandle>& Handles)
	{
		Pipeline.BeginTick();
		for (FPerfHandle& Handle : Handles)
		{
			Handle.ReleaseEntityData();
		}
		Pipeline.EndTick();
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// SteadyStateTick
	////////////////////////////////////////////////////////////////////////////////////////////////////

	void RunSteadyStateCase(const int32 NumEntities, const int32 DirtyPercent)
	{
		FPerfPipeline Pipeline;
		TArray<FPerfHandle> Handles;
		Handles.Reserve(NumEntities);

		Pipeline.BeginTick();
		for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
		{
			Handles.Add(SpawnFullEntity(Pipeline, double(EntityIndex)));
		}
		Pipeline.EndTick();

		const int32 NumDirtyPerFrame = NumEntities * DirtyPercent / 100;
		double WriteCounter = 1.0;

		FPhaseSamples BeginTickSamples, MutateSamples, EndTickSamples, InterpolateSamples, GarbageCollectSamples;

		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			const double BeginTickSeconds = Pipeline.BeginTick();

			const double MutateStartSeconds = FPlatformTime::Seconds();
			for (int32 DirtyIndex = 0; DirtyIndex < NumDirtyPerFrame; ++DirtyIndex)
			{
				FPerfTransformComponent Transform;
				Transform.Matrix.M[3][0] = (WriteCounter += 1.0); // unique translation: every write is a real change
				Handles[DirtyIndex].SetComponentData(MoveTemp(Transform));
			}
			const double MutateSeconds = FPlatformTime::Seconds() - MutateStartSeconds;

			const double EndTickSeconds = Pipeline.EndTick();
			const double InterpolateSeconds = Pipeline.RenderMid();
			const double GarbageCollectSeconds = Pipeline.GarbageCollect();

			if (FrameIndex >= GWarmupFrames)
			{
				BeginTickSamples.Add(BeginTickSeconds);
				MutateSamples.Add(MutateSeconds);
				EndTickSamples.Add(EndTickSeconds);
				InterpolateSamples.Add(InterpolateSeconds);
				GarbageCollectSamples.Add(GarbageCollectSeconds);
			}
		}

		CHECK_EQUAL(Pipeline.Game().NumStoredEntities(), NumEntities);

		char Config[64];
		snprintf(Config, sizeof(Config), "%d entities, %d%% dirty", NumEntities, DirtyPercent);
		BeginTickSamples.PrintRow("SteadyStateTick", Config, "BeginProducerTick");
		MutateSamples.PrintRow("SteadyStateTick", Config, "SetComponentData");
		EndTickSamples.PrintRow("SteadyStateTick", Config, "EndProducerTick");
		InterpolateSamples.PrintRow("SteadyStateTick", Config, "BeginConsumerFrame");
		GarbageCollectSamples.PrintRow("SteadyStateTick", Config, "EndConsumerFrame");

		ReleaseHandles(Pipeline, Handles);
		Pipeline.Exit();
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// InterpolationBreakdown
	////////////////////////////////////////////////////////////////////////////////////////////////////

	enum class EInterpolationTiming { MidFrame, ExactTick };

	template<typename ComponentType, typename MakeComponentType>
	void RunInterpolationCase(const char* Config, const int32 NumEntities, const EInterpolationTiming Timing,
		const bool bMutateEachFrame, MakeComponentType&& MakeComponent)
	{
		FPerfPipeline Pipeline;
		TArray<FPerfHandle> Handles;
		Handles.Reserve(NumEntities);

		double WriteCounter = 1.0;

		Pipeline.BeginTick();
		for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
		{
			FPerfHandle Handle = Pipeline.Game().AddEntityData(FPerfEntity());
			Handle.SetComponentData(MakeComponent(WriteCounter += 1.0));
			Handles.Add(MoveTemp(Handle));
		}
		Pipeline.EndTick();

		FPhaseSamples MutateSamples, InterpolateSamples;

		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			Pipeline.BeginTick();

			const double MutateStartSeconds = FPlatformTime::Seconds();
			if (bMutateEachFrame)
			{
				for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
				{
					Handles[EntityIndex].SetComponentData(MakeComponent(WriteCounter += 1.0));
				}
			}
			const double MutateSeconds = FPlatformTime::Seconds() - MutateStartSeconds;

			Pipeline.EndTick();
			const double InterpolateSeconds = (Timing == EInterpolationTiming::MidFrame) ? Pipeline.RenderMid() : Pipeline.RenderExact();
			Pipeline.GarbageCollect();

			if (FrameIndex >= GWarmupFrames)
			{
				MutateSamples.Add(MutateSeconds);
				InterpolateSamples.Add(InterpolateSeconds);
			}
		}

		CHECK_EQUAL(Pipeline.Render().template NumValidComponents<ComponentType>(), NumEntities);

		MutateSamples.PrintRow("InterpBreakdown", Config, "SetComponentData");
		InterpolateSamples.PrintRow("InterpBreakdown", Config, "BeginConsumerFrame");

		ReleaseHandles(Pipeline, Handles);
		Pipeline.Exit();
	}

	/** Legacy baseline: the pre-StateStream path where GT computes the pose, copies it into a
	 *  render-command payload (alloc + memcpy), and the RT command copies it into the mesh object's
	 *  staging array. No StateStream involved - this is the bar the stream path is measured against. */
	void RunLegacyBaselineCase(const char* Config, const int32 NumEntities, const int32 NumBones)
	{
		TArray<FMatrix44f> SourcePose;
		SourcePose.Init(FMatrix44f::Identity, NumBones);

		TArray<TArray<FMatrix44f>> MeshObjectPoses;
		MeshObjectPoses.SetNum(NumEntities);
		for (TArray<FMatrix44f>& Pose : MeshObjectPoses)
		{
			Pose.SetNum(NumBones);
		}

		double WriteCounter = 1.0;
		FPhaseSamples EnqueueSamples, ApplySamples;

		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			SourcePose[0].M[3][0] = float(WriteCounter += 1.0);

			// GT: one payload copy per mesh (the render-command capture)
			TArray<TArray<FMatrix44f>> Payloads;
			Payloads.Reserve(NumEntities);
			const double EnqueueStartSeconds = FPlatformTime::Seconds();
			for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
			{
				Payloads.Add(SourcePose);
			}
			const double EnqueueSeconds = FPlatformTime::Seconds() - EnqueueStartSeconds;

			// RT: command execution copies the payload into the mesh object's staging array
			const double ApplyStartSeconds = FPlatformTime::Seconds();
			for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
			{
				MeshObjectPoses[EntityIndex] = Payloads[EntityIndex];
			}
			const double ApplySeconds = FPlatformTime::Seconds() - ApplyStartSeconds;

			if (FrameIndex >= GWarmupFrames)
			{
				EnqueueSamples.Add(EnqueueSeconds);
				ApplySamples.Add(ApplySeconds);
			}
		}

		CHECK(MeshObjectPoses.Last()[0].M[3][0] != 0.0f);

		EnqueueSamples.PrintRow("InterpBreakdown", Config, "GT enqueue copy");
		ApplySamples.PrintRow("InterpBreakdown", Config, "RT apply copy");
	}

	/** Decomposed-bones design candidate, measured end to end: stream blend (BeginConsumerFrame) plus the
	 *  compose-to-matrix pass the consumer must now run (the cost matrix storage pays implicitly). */
	void RunDecomposedBonesCase(const char* Config, const int32 NumEntities, const int32 NumBones, const EInterpolationTiming Timing)
	{
		FPerfPipeline Pipeline;
		TArray<FPerfHandle> Handles;
		Handles.Reserve(NumEntities);

		const auto MakeBones = [NumBones](const double Seed)
		{
			FPerfBonesDecomposedComponent Bones;
			Bones.Bones.SetNum(NumBones);
			Bones.Bones[0].Translation.X = float(Seed);
			return Bones;
		};

		double WriteCounter = 1.0;

		Pipeline.BeginTick();
		for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
		{
			FPerfHandle Handle = Pipeline.Game().AddEntityData(FPerfEntity());
			Handle.SetComponentData(MakeBones(WriteCounter += 1.0));
			Handles.Add(MoveTemp(Handle));
		}
		Pipeline.EndTick();

		// Persistent consumption target - stands in for the mesh object's bone staging buffers.
		TArray<TArray<FMatrix44f>> ComposedPoses;
		ComposedPoses.SetNum(NumEntities);
		for (TArray<FMatrix44f>& Pose : ComposedPoses)
		{
			Pose.SetNum(NumBones);
		}

		FPhaseSamples MutateSamples, InterpolateSamples, ComposeSamples;

		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			Pipeline.BeginTick();

			const double MutateStartSeconds = FPlatformTime::Seconds();
			for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
			{
				Handles[EntityIndex].SetComponentData(MakeBones(WriteCounter += 1.0));
			}
			const double MutateSeconds = FPlatformTime::Seconds() - MutateStartSeconds;

			Pipeline.EndTick();
			const double InterpolateSeconds = (Timing == EInterpolationTiming::MidFrame) ? Pipeline.RenderMid() : Pipeline.RenderExact();

			const double ComposeStartSeconds = FPlatformTime::Seconds();
			for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
			{
				const FPerfBonesDecomposedComponent& Component =
					Pipeline.Render().GetComponentData<FPerfBonesDecomposedComponent>(Handles[EntityIndex].GetEntityIndex());
				TArray<FMatrix44f>& OutPose = ComposedPoses[EntityIndex];
				const int32 BoneCount = FMath::Min(Component.Bones.Num(), OutPose.Num());
				for (int32 BoneIndex = 0; BoneIndex < BoneCount; ++BoneIndex)
				{
					const FPerfBoneTransform& Bone = Component.Bones[BoneIndex];
					OutPose[BoneIndex] = FTransform3f(Bone.Rotation, Bone.Translation, Bone.Scale).ToMatrixWithScale();
				}
			}
			const double ComposeSeconds = FPlatformTime::Seconds() - ComposeStartSeconds;

			Pipeline.GarbageCollect();

			if (FrameIndex >= GWarmupFrames)
			{
				MutateSamples.Add(MutateSeconds);
				InterpolateSamples.Add(InterpolateSeconds);
				ComposeSamples.Add(ComposeSeconds);
			}
		}

		CHECK_EQUAL(Pipeline.Render().NumValidComponents<FPerfBonesDecomposedComponent>(), NumEntities);

		MutateSamples.PrintRow("InterpBreakdown", Config, "SetComponentData");
		InterpolateSamples.PrintRow("InterpBreakdown", Config, "BeginConsumerFrame");
		ComposeSamples.PrintRow("InterpBreakdown", Config, "ComposePose");

		ReleaseHandles(Pipeline, Handles);
		Pipeline.Exit();
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// SparseComponent
	////////////////////////////////////////////////////////////////////////////////////////////////////

	void RunSparseCase(const char* Config, const int32 NumCrowdEntities, const int32 NumHeavyEntities, const int32 NumBones)
	{
		FPerfPipeline Pipeline;
		TArray<FPerfHandle> Handles;
		Handles.Reserve(NumCrowdEntities);

		const auto MakeBones = [NumBones](const double Seed)
		{
			FPerfBonesComponent Bones;
			Bones.Bones.Init(FMatrix44f::Identity, NumBones);
			Bones.Bones[0].M[3][0] = float(Seed);
			return Bones;
		};

		// The first NumHeavyEntities carry the bone array; the rest are the never-dirty crowd.
		Pipeline.BeginTick();
		for (int32 EntityIndex = 0; EntityIndex < NumCrowdEntities; ++EntityIndex)
		{
			FPerfHandle Handle = Pipeline.Game().AddEntityData(FPerfEntity());
			Handle.SetComponentData(FSmall0());
			if (EntityIndex < NumHeavyEntities)
			{
				Handle.SetComponentData(MakeBones(double(EntityIndex)));
			}
			Handles.Add(MoveTemp(Handle));
		}
		Pipeline.EndTick();

		double WriteCounter = 1.0;
		FPhaseSamples MutateSamples, InterpolateSamples;

		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			Pipeline.BeginTick();

			const double MutateStartSeconds = FPlatformTime::Seconds();
			for (int32 HeavyIndex = 0; HeavyIndex < NumHeavyEntities; ++HeavyIndex)
			{
				Handles[HeavyIndex].SetComponentData(MakeBones(WriteCounter += 1.0));
			}
			const double MutateSeconds = FPlatformTime::Seconds() - MutateStartSeconds;

			Pipeline.EndTick();
			const double InterpolateSeconds = Pipeline.RenderMid();
			Pipeline.GarbageCollect();

			if (FrameIndex >= GWarmupFrames)
			{
				MutateSamples.Add(MutateSeconds);
				InterpolateSamples.Add(InterpolateSeconds);
			}
		}

		CHECK_EQUAL(Pipeline.Render().NumValidComponents<FSmall0>(), NumCrowdEntities);
		CHECK_EQUAL(Pipeline.Render().NumValidComponents<FPerfBonesComponent>(), NumHeavyEntities);

		MutateSamples.PrintRow("SparseComponent", Config, "SetComponentData");
		InterpolateSamples.PrintRow("SparseComponent", Config, "BeginConsumerFrame");

		ReleaseHandles(Pipeline, Handles);
		Pipeline.Exit();
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// ScaleAndSeals
	////////////////////////////////////////////////////////////////////////////////////////////////////

	double ToMB(const uint64 Bytes)
	{
		return double(Bytes) / (1024.0 * 1024.0);
	}

	/** One row of what the producer and its consumers hold besides the component values */
	void PrintMemoryStats(const char* Scenario, const char* Config, const FStreamMemoryStats& Stats, const uint32 NumRetainedTicks, const int32 NumPooledTicks)
	{
		printf("  %-22s | %-38s | held %8.1f MB = entities %8.1f + components %8.1f + overhead %8.1f (%u retained + %d pooled ticks)\n",
			Scenario, Config, ToMB(Stats.GetBookkeepingBytes()), ToMB(Stats.EntityBytes), ToMB(Stats.ComponentBytes - Stats.ValueBytes),
			ToMB(Stats.OverheadBytes), NumRetainedTicks, NumPooledTicks);
	}

	void RunScaleAndSealsCase(const int32 NumEntities, const int32 DirtyPercent, const int32 NumSeals, const int32 NumConsumers)
	{
		FPerfPipeline Pipeline;
		Pipeline.AddExtraConsumers(NumConsumers - 1);
		TArray<FPerfHandle> Handles;
		Handles.Reserve(NumEntities);

		Pipeline.BeginTick();
		for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
		{
			Handles.Add(SpawnFullEntity(Pipeline, double(EntityIndex)));
		}
		Pipeline.EndTick();

		const double StartMB = UsedPhysicalMB();
		const int32 NumDirtyPerSeal = NumEntities * DirtyPercent / 100 / NumSeals;
		double WriteCounter = 1.0;
		int32 DirtyCursor = 0;

		FPhaseSamples ProducerSamples, ConsumerSamples, GarbageCollectSamples;

		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			// Every seal of a frame shares its time, as with the scene updates of one engine frame
			double ProducerSeconds = Pipeline.BeginTick();
			for (int32 SealIndex = 0; SealIndex < NumSeals; ++SealIndex)
			{
				const double MutateStartSeconds = FPlatformTime::Seconds();
				for (int32 DirtyIndex = 0; DirtyIndex < NumDirtyPerSeal; ++DirtyIndex)
				{
					FPerfTransformComponent Transform;
					Transform.Matrix.M[3][0] = (WriteCounter += 1.0);
					Handles[DirtyCursor++ % NumEntities].SetComponentData(MoveTemp(Transform));
				}
				ProducerSeconds += FPlatformTime::Seconds() - MutateStartSeconds;
				ProducerSeconds += (SealIndex + 1 < NumSeals) ? Pipeline.Seal() : Pipeline.EndTick();
			}
			const double ConsumerSeconds = Pipeline.RenderMidAll();
			const double GarbageCollectSeconds = Pipeline.GarbageCollectAll();

			if (FrameIndex >= GWarmupFrames)
			{
				ProducerSamples.Add(ProducerSeconds);
				ConsumerSamples.Add(ConsumerSeconds);
				GarbageCollectSamples.Add(GarbageCollectSeconds);
			}
		}

		CHECK_EQUAL(Pipeline.Game().NumStoredEntities(), NumEntities);

		const FStreamMemoryStats MemoryStats = Pipeline.GetMemoryStats();
		const uint32 NumRetainedTicks = Pipeline.Game().NumProducerTicks();
		const int32 NumPooledTicks = Pipeline.Game().NumPooledTicks();

		char Config[64];
		snprintf(Config, sizeof(Config), "%d ent, %d%% dirty, %d seal, %d cons", NumEntities, DirtyPercent, NumSeals, NumConsumers);
		ProducerSamples.PrintRow("ScaleAndSeals", Config, "Producer frame");
		ConsumerSamples.PrintRow("ScaleAndSeals", Config, "BeginConsumerFrame");
		GarbageCollectSamples.PrintRow("ScaleAndSeals", Config, "EndConsumerFrame");
		PrintMemoryStats("ScaleAndSeals", Config, MemoryStats, NumRetainedTicks, NumPooledTicks);
		printf("  %-22s | %-38s | process memory +%8.1f MB\n", "ScaleAndSeals", Config, UsedPhysicalMB() - StartMB);

		ReleaseHandles(Pipeline, Handles);
		Pipeline.Exit();
	}

	////////////////////////////////////////////////////////////////////////////////////////////////////
	// StalledConsumer
	////////////////////////////////////////////////////////////////////////////////////////////////////

	void RunStalledConsumerCase(const int32 NumSeals)
	{
		constexpr int32 NumEntities = 100000;
		constexpr int32 DirtyPercent = 1;
		constexpr int32 StallFrames = 300;
		constexpr int32 ResumeFrames = 32;

		FPerfPipeline Pipeline;
		Pipeline.AddExtraConsumers(1);
		FStateStreamConsumer& FastConsumer = *Pipeline.Consumer;
		FStateStreamConsumer& StalledConsumer = *Pipeline.ExtraConsumers[0];

		TArray<FPerfHandle> Handles;
		Handles.Reserve(NumEntities);
		Pipeline.BeginTick();
		for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
		{
			Handles.Add(SpawnFullEntity(Pipeline, double(EntityIndex)));
		}
		Pipeline.EndTick();

		const int32 NumDirtyPerSeal = NumEntities * DirtyPercent / 100 / NumSeals;
		double WriteCounter = 1.0;
		int32 DirtyCursor = 0;

		const double StartMB = UsedPhysicalMB();
		double PeakMB = StartMB;
		uint64 PeakHeldBytes = 0;
		uint32 PeakRetainedTicks = 0;

		const int32 StallStart = GWarmupFrames;
		const int32 StallEnd = StallStart + StallFrames;
		for (int32 FrameIndex = 0; FrameIndex < StallEnd + ResumeFrames; ++FrameIndex)
		{
			const bool bIsStalled = FrameIndex >= StallStart && FrameIndex < StallEnd;

			Pipeline.BeginTick();
			for (int32 SealIndex = 0; SealIndex < NumSeals; ++SealIndex)
			{
				for (int32 DirtyIndex = 0; DirtyIndex < NumDirtyPerSeal; ++DirtyIndex)
				{
					FPerfTransformComponent Transform;
					Transform.Matrix.M[3][0] = (WriteCounter += 1.0);
					Handles[DirtyCursor++ % NumEntities].SetComponentData(MoveTemp(Transform));
				}
				if (SealIndex + 1 < NumSeals)
				{
					Pipeline.Seal();
				}
				else
				{
					Pipeline.EndTick();
				}
			}

			FastConsumer.BeginConsumerFrame(Pipeline.TickTime());
			if (!bIsStalled)
			{
				StalledConsumer.BeginConsumerFrame(Pipeline.TickTime());
			}

			FastConsumer.EndConsumerFrame();
			if (!bIsStalled)
			{
				StalledConsumer.EndConsumerFrame();
			}

			PeakRetainedTicks = FMath::Max(PeakRetainedTicks, Pipeline.Game().NumProducerTicks());
			PeakHeldBytes = FMath::Max(PeakHeldBytes, Pipeline.GetMemoryStats().GetTotalBytes());
			PeakMB = FMath::Max(PeakMB, UsedPhysicalMB());
		}

		char Config[64];
		snprintf(Config, sizeof(Config), "%d ent, %d%% dirty, %d seal, stall %d", NumEntities, DirtyPercent, NumSeals, StallFrames);
		printf("  %-22s | %-38s | peak %u retained ticks, %7.1f MB held | process memory peak +%8.1f MB, end +%8.1f MB, retained after resume %u\n",
			"StalledConsumer", Config, PeakRetainedTicks, ToMB(PeakHeldBytes), PeakMB - StartMB, UsedPhysicalMB() - StartMB,
			Pipeline.Game().NumProducerTicks());
		PrintMemoryStats("StalledConsumer", Config, Pipeline.GetMemoryStats(), Pipeline.Game().NumProducerTicks(), Pipeline.Game().NumPooledTicks());

		ReleaseHandles(Pipeline, Handles);
		Pipeline.Exit();
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////
// TEST CASES
////////////////////////////////////////////////////////////////////////////////////////////////////

TEST_CASE("StateStream::LinearMatrixLerp", "[StateStream]")
{
	// Correctness guard for the linear matrix lerp: quantifies the approximation against the exact
	// decompose+blend+recompose reference so the error model the design relies on stays true.
	using namespace UE::StateStream;

	const FQuat4f FromRotation(FVector3f(0.0f, 0.0f, 1.0f), FMath::DegreesToRadians(10.0f));
	const FQuat4f ToRotation(FVector3f(0.0f, 0.0f, 1.0f), FMath::DegreesToRadians(16.0f));
	const FMatrix44f From = FTransform3f(FromRotation, FVector3f(0.0f, 0.0f, 0.0f), FVector3f::OneVector).ToMatrixWithScale();
	const FMatrix44f To = FTransform3f(ToRotation, FVector3f(10.0f, 20.0f, 30.0f), FVector3f::OneVector).ToMatrixWithScale();

	// Mid-blend vs the exact reference: for a 6-degree per-tick delta the deviation on a 100-unit
	// lever arm must stay in the sub-unit range (predicted ~0.15 = the cos(theta/2) chord dip).
	FStateStreamInterpolateContext MidContext;
	MidContext.Factor = 0.5;
	FMatrix44f Mid;
	StateStreamInterpolateLinear(MidContext, Mid, From, To);

	FTransform3f Reference;
	Reference.Blend(FTransform3f(From), FTransform3f(To), 0.5f);
	const FMatrix44f ReferenceMatrix = Reference.ToMatrixWithScale();

	const FVector3f TestPoints[] = { FVector3f(100, 0, 0), FVector3f(0, 100, 0), FVector3f(0, 0, 100), FVector3f(50, 50, 50) };
	for (const FVector3f& Point : TestPoints)
	{
		const float Deviation = (Mid.TransformPosition(Point) - ReferenceMatrix.TransformPosition(Point)).Size();
		CHECK(Deviation < 1.0f);
	}

	// Endpoints are bit-exact through the array wrapper (bulk-copy shortcut, no arithmetic).
	TArray<FMatrix44f> FromArray, ToArray, OutArray;
	FromArray.Add(From);
	ToArray.Add(To);
	FStateStreamInterpolateContext EndpointContext;
	EndpointContext.Factor = 0.0;
	StateStreamInterpolateLinear(EndpointContext, OutArray, FromArray, ToArray);
	CHECK(FMemory::Memcmp(&OutArray[0], &From, sizeof(FMatrix44f)) == 0);
	EndpointContext.Factor = 1.0;
	StateStreamInterpolateLinear(EndpointContext, OutArray, FromArray, ToArray);
	CHECK(FMemory::Memcmp(&OutArray[0], &To, sizeof(FMatrix44f)) == 0);

	// Documented failure mode: a 90-degree delta in ONE tick shrinks the basis by cos(45deg) at the
	// midpoint. This pins the known approximation behavior so a future kernel change that alters it
	// (better or worse) is noticed.
	const FMatrix44f Identity = FMatrix44f::Identity;
	const FMatrix44f Quarter = FTransform3f(FQuat4f(FVector3f(0.0f, 0.0f, 1.0f), FMath::DegreesToRadians(90.0f)),
		FVector3f::ZeroVector, FVector3f::OneVector).ToMatrixWithScale();
	FMatrix44f MidQuarter;
	StateStreamInterpolateLinear(MidContext, MidQuarter, Identity, Quarter);
	const float BasisLength = MidQuarter.TransformVector(FVector3f(1, 0, 0)).Size();
	CHECK(FMath::IsNearlyEqual(BasisLength, 0.7071f, 0.01f));
}

TEST_CASE("StateStream::AdaptiveMatrixLerp", "[StateStream]")
{
	// Guard for the adaptive kernel's two regimes. Large deltas are the reason it exists: a low game
	// tick rate makes turn-in-place counter-rotate a whole bone palette 40-90 degrees in ONE tick,
	// where the pure chord shrinks the basis by cos(theta/2) mid-blend (a visible full-mesh pulse) -
	// those elements must restore their axis lengths and match the decompose+blend REFERENCE below
	// (the kernel itself never decomposes; see StateStreamInterpolateAdaptive). Small deltas must
	// keep taking the linear path bit-for-bit, preserving the kernel's cost profile.
	using namespace UE::StateStream;

	const auto MakeYawMatrix = [](const float Degrees, const FVector3f& Translation)
	{
		return FTransform3f(FQuat4f(FVector3f(0.0f, 0.0f, 1.0f), FMath::DegreesToRadians(Degrees)),
			Translation, FVector3f::OneVector).ToMatrixWithScale();
	};

	FStateStreamInterpolateContext MidContext;
	MidContext.Factor = 0.5;

	// 65-degree delta: exact path. Scale must hold ~1 (the chord would give cos(32.5deg) ~0.845) and
	// the result must match the decompose+blend reference on a 100-unit lever arm.
	{
		const TArray<FMatrix44f> FromArray = { MakeYawMatrix(10.0f, FVector3f::ZeroVector) };
		const TArray<FMatrix44f> ToArray = { MakeYawMatrix(75.0f, FVector3f(10.0f, 20.0f, 30.0f)) };
		TArray<FMatrix44f> OutArray;
		StateStreamInterpolateAdaptive(MidContext, OutArray, FromArray, ToArray);

		CHECK(FMath::Abs(OutArray[0].GetScaledAxis(EAxis::X).Size() - 1.0f) < 0.005f);
		CHECK(FMath::Abs(OutArray[0].GetScaledAxis(EAxis::Y).Size() - 1.0f) < 0.005f);

		FTransform3f Reference;
		Reference.Blend(FTransform3f(FromArray[0]), FTransform3f(ToArray[0]), 0.5f);
		const FMatrix44f ReferenceMatrix = Reference.ToMatrixWithScale();
		const FVector3f TestPoints[] = { FVector3f(100, 0, 0), FVector3f(0, 100, 0), FVector3f(0, 0, 100) };
		for (const FVector3f& Point : TestPoints)
		{
			CHECK((OutArray[0].TransformPosition(Point) - ReferenceMatrix.TransformPosition(Point)).Size() < 0.1f);
		}
	}

	// 6-degree delta: linear path, bit-identical to the linear kernel.
	{
		const TArray<FMatrix44f> FromArray = { MakeYawMatrix(10.0f, FVector3f::ZeroVector) };
		const TArray<FMatrix44f> ToArray = { MakeYawMatrix(16.0f, FVector3f(10.0f, 20.0f, 30.0f)) };
		TArray<FMatrix44f> OutAdaptive, OutLinear;
		StateStreamInterpolateAdaptive(MidContext, OutAdaptive, FromArray, ToArray);
		StateStreamInterpolateLinear(MidContext, OutLinear, FromArray, ToArray);
		CHECK(FMemory::Memcmp(&OutAdaptive[0], &OutLinear[0], sizeof(FMatrix44f)) == 0);
	}

	// Mixed palette: both regimes in one array - each element independently picks its path.
	{
		const TArray<FMatrix44f> FromArray = { MakeYawMatrix(10.0f, FVector3f::ZeroVector), MakeYawMatrix(10.0f, FVector3f::ZeroVector) };
		const TArray<FMatrix44f> ToArray = { MakeYawMatrix(16.0f, FVector3f::ZeroVector), MakeYawMatrix(75.0f, FVector3f::ZeroVector) };
		TArray<FMatrix44f> OutArray;
		StateStreamInterpolateAdaptive(MidContext, OutArray, FromArray, ToArray);
		CHECK(FMath::Abs(OutArray[1].GetScaledAxis(EAxis::X).Size() - 1.0f) < 0.005f);
	}

	// The single-matrix overload takes the same kernel: no shrink, the translation lerped
	{
		const FMatrix44f From = MakeYawMatrix(10.0f, FVector3f::ZeroVector);
		const FMatrix44f To = MakeYawMatrix(75.0f, FVector3f(10.0f, 20.0f, 30.0f));
		FMatrix44f Out;
		StateStreamInterpolate(MidContext, Out, From, To);
		CHECK(FMath::Abs(Out.GetScaledAxis(EAxis::X).Size() - 1.0f) < 0.005f);
		CHECK((Out.GetOrigin() - FVector3f(5.0f, 10.0f, 15.0f)).Size() < 0.001f);
	}

	// Sheared/scaled bone at rest (the retargeted-clavicle regression): identical endpoints must come
	// back BIT-identical. FTransform cannot represent shear, so any decompose-based blend returns the
	// true matrix at the endpoints but a flattened one mid-blend - alternating the bone between two
	// configurations at sub-frame rate even when the pose is static.
	{
		// Rotation * non-uniform scale * rotation => non-orthogonal columns (true shear).
		const FMatrix44f Sheared =
			FTransform3f(FQuat4f(FVector3f(0.0f, 0.0f, 1.0f), FMath::DegreesToRadians(30.0f)),
				FVector3f(5.0f, 6.0f, 7.0f), FVector3f(1.0f, 1.3f, 0.7f)).ToMatrixWithScale() *
			FTransform3f(FQuat4f(FVector3f(1.0f, 0.0f, 0.0f), FMath::DegreesToRadians(25.0f)),
				FVector3f::ZeroVector, FVector3f::OneVector).ToMatrixWithScale();
		const TArray<FMatrix44f> FromArray = { Sheared };
		const TArray<FMatrix44f> ToArray = { Sheared };
		TArray<FMatrix44f> OutArray;
		StateStreamInterpolateAdaptive(MidContext, OutArray, FromArray, ToArray);
		CHECK(FMemory::Memcmp(&OutArray[0], &Sheared, sizeof(FMatrix44f)) == 0);
	}
}

TEST_CASE("StateStream::AdaptiveMatrixLerpDouble", "[StateStream]")
{
	// FMatrix blends take the adaptive kernel: the plain lerp for small rotation deltas, the axis lengths restored for
	// large ones, the endpoints exact and shear kept
	using namespace UE::StateStream;

	const auto MakeYawMatrix = [](const double Degrees, const FVector& Translation)
	{
		return FTransform(FQuat(FVector(0.0, 0.0, 1.0), FMath::DegreesToRadians(Degrees)), Translation, FVector::OneVector).ToMatrixWithScale();
	};

	FStateStreamInterpolateContext MidContext;
	MidContext.Factor = 0.5;

	// 65-degree delta: no shrink, and within a tenth of a unit of the rigid blend on a 100-unit lever arm
	{
		const FMatrix From = MakeYawMatrix(10.0, FVector::ZeroVector);
		const FMatrix To = MakeYawMatrix(75.0, FVector(10.0, 20.0, 30.0));
		FMatrix Out;
		StateStreamInterpolate(MidContext, Out, From, To);
		CHECK(FMath::Abs(Out.GetScaledAxis(EAxis::X).Size() - 1.0) < 0.005);
		CHECK(FMath::Abs(Out.GetScaledAxis(EAxis::Y).Size() - 1.0) < 0.005);

		FMatrix Reference;
		Private::InterpolateMatrixDecomposed(Reference, From, To, MidContext.Factor);
		const FVector TestPoints[] = { FVector(100, 0, 0), FVector(0, 100, 0), FVector(0, 0, 100) };
		for (const FVector& Point : TestPoints)
		{
			CHECK((Out.TransformPosition(Point) - Reference.TransformPosition(Point)).Size() < 0.1);
		}
	}

	// 6-degree delta: the element-wise lerp
	{
		const FMatrix From = MakeYawMatrix(10.0, FVector::ZeroVector);
		const FMatrix To = MakeYawMatrix(16.0, FVector(10.0, 20.0, 30.0));
		FMatrix Out;
		StateStreamInterpolate(MidContext, Out, From, To);
		for (int32 RowIndex = 0; RowIndex < 4; ++RowIndex)
		{
			for (int32 ColumnIndex = 0; ColumnIndex < 4; ++ColumnIndex)
			{
				CHECK(Out.M[RowIndex][ColumnIndex] == From.M[RowIndex][ColumnIndex] + (To.M[RowIndex][ColumnIndex] - From.M[RowIndex][ColumnIndex]) * 0.5);
			}
		}
	}

	// The endpoints, and a sheared matrix blended with itself, come back bit-identical
	{
		const FMatrix Sheared =
			FTransform(FQuat(FVector(0.0, 0.0, 1.0), FMath::DegreesToRadians(30.0)), FVector(5.0, 6.0, 7.0), FVector(1.0, 1.3, 0.7)).ToMatrixWithScale() *
			FTransform(FQuat(FVector(1.0, 0.0, 0.0), FMath::DegreesToRadians(25.0)), FVector::ZeroVector, FVector::OneVector).ToMatrixWithScale();
		const FMatrix Other = MakeYawMatrix(40.0, FVector(1.0, 2.0, 3.0));
		FMatrix Out;
		StateStreamInterpolate(MidContext, Out, Sheared, Sheared);
		CHECK(FMemory::Memcmp(&Out, &Sheared, sizeof(FMatrix)) == 0);

		FStateStreamInterpolateContext EndpointContext;
		EndpointContext.Factor = 0.0;
		StateStreamInterpolate(EndpointContext, Out, Sheared, Other);
		CHECK(FMemory::Memcmp(&Out, &Sheared, sizeof(FMatrix)) == 0);
		EndpointContext.Factor = 1.0;
		StateStreamInterpolate(EndpointContext, Out, Sheared, Other);
		CHECK(FMemory::Memcmp(&Out, &Other, sizeof(FMatrix)) == 0);
	}
}

TEST_CASE("StateStream::BoundsLerpDoubleFactor", "[StateStream]")
{
	// Far from the world origin, the bounds origin blends with the same double factor as the matrix that places the primitive: a float
	// factor (0.50000001 rounds to 0.5) would leave them 0.1 unit apart at 1e7
	using namespace UE::StateStream;

	const FMatrix From = FTranslationMatrix(FVector::ZeroVector);
	const FMatrix To = FTranslationMatrix(FVector(1.0e7, 0.0, 0.0));
	const FBoxSphereBounds LocalBounds(FVector::ZeroVector, FVector(1.0), 1.0);

	FStateStreamInterpolateContext Context;
	Context.Factor = 0.50000001;
	REQUIRE(double(float(Context.Factor)) != Context.Factor);

	FMatrix Blended;
	FBoxSphereBounds WorldBounds;
	InterpolateBoundedMatrix(Context, Blended, WorldBounds, From, To, LocalBounds.TransformBy(From), LocalBounds.TransformBy(To), LocalBounds, LocalBounds);

	CHECK(FMath::Abs(WorldBounds.Origin.X - Blended.GetOrigin().X) < 1.0e-6);
	CHECK(FMath::Abs(WorldBounds.Origin.X - 1.0e7 * Context.Factor) < 1.0e-6);
}

TEST_CASE("StateStream::AdaptiveMatrixLerpBounds", "[StateStream]")
{
	// The world bounds blend on their own: the plain lerp keeps every point inside the blended box, a stretched one (large rotation
	// within the tick) does not, and InterpolateBoundedMatrix (UE::StateStream::Primitive::FTransformComponent's blend) covers it
	using namespace UE::StateStream;

	const auto MakeYawMatrix = [](const double Degrees)
	{
		return FTransform(FQuat(FVector(0.0, 0.0, 1.0), FMath::DegreesToRadians(Degrees)), FVector(50.0, -20.0, 10.0), FVector::OneVector).ToMatrixWithScale();
	};

	// A long, thin primitive
	const FBoxSphereBounds LocalBounds(FBox(FVector(-100.0, -1.0, -1.0), FVector(100.0, 1.0, 1.0)));
	const FVector LocalCorners[] = { FVector(-100, -1, -1), FVector(100, -1, -1), FVector(-100, 1, -1), FVector(100, 1, -1),
		FVector(-100, -1, 1), FVector(100, -1, 1), FVector(-100, 1, 1), FVector(100, 1, 1) };

	FStateStreamInterpolateContext MidContext;
	MidContext.Factor = 0.5;

	// Whether the blended world bounds hold the primitive at the blended matrix, and the stretch the blend applied
	const auto BlendCovers = [&](const double FromDegrees, const double ToDegrees, double& OutStretch, const bool bWithLocalBounds)
	{
		const FMatrix From = MakeYawMatrix(FromDegrees);
		const FMatrix To = MakeYawMatrix(ToDegrees);
		FMatrix Blended;
		FBoxSphereBounds WorldBounds;
		if (bWithLocalBounds)
		{
			InterpolateBoundedMatrix(MidContext, Blended, WorldBounds, From, To, LocalBounds.TransformBy(From), LocalBounds.TransformBy(To), LocalBounds, LocalBounds);
		}
		else
		{
			StateStreamInterpolate(MidContext, WorldBounds, LocalBounds.TransformBy(From), LocalBounds.TransformBy(To));
		}
		FMatrix Lerped;
		OutStretch = Private::InterpolateMatrixAdaptive(Lerped, From, To, MidContext.Factor);
		CHECK((!bWithLocalBounds || FMemory::Memcmp(&Lerped, &Blended, sizeof(FMatrix)) == 0));
		Blended = Lerped;
		const FBox Box = WorldBounds.GetBox().ExpandBy(UE_KINDA_SMALL_NUMBER);
		bool bCovers = true;
		for (const FVector& Corner : LocalCorners)
		{
			bCovers &= Box.IsInsideOrOn(Blended.TransformPosition(Corner));
		}
		return bCovers;
	};

	// A small rotation: the plain lerp, already covered by the blended world bounds
	double Stretch = 0.0;
	CHECK(BlendCovers(10.0, 16.0, Stretch, false));
	CHECK_EQUAL(Stretch, 1.0);

	// A large one: the stretch moves the primitive's ends out of the blended world bounds, which the local bounds at the blended
	// matrix cover
	CHECK(!BlendCovers(0.0, 150.0, Stretch, false));
	CHECK(Stretch > 1.0);
	CHECK(BlendCovers(0.0, 150.0, Stretch, true));
	CHECK(BlendCovers(0.0, 90.0, Stretch, true));
}

TEST_CASE("StateStream::BoundsCoverChangingGeometry", "[StateStream]")
{
	// A primitive whose geometry changes with its matrix (local half extent 3 -> 1 while its scale goes 1 -> 3): both ends' world bounds
	// are 3 wide, but the proxy shows one tick's geometry or the other at the blended scale (2), up to 6 wide. InterpolateBoundedMatrix
	// (UE::StateStream::Primitive::FTransformComponent's blend) places both ticks' local bounds at the blended matrix.
	using namespace UE::StateStream;

	const FMatrix From = FScaleMatrix(FVector(1.0));
	const FMatrix To = FScaleMatrix(FVector(3.0));
	const FBoxSphereBounds FromLocalBounds(FVector::ZeroVector, FVector(3.0), FMath::Sqrt(27.0));
	const FBoxSphereBounds ToLocalBounds(FVector::ZeroVector, FVector(1.0), FMath::Sqrt(3.0));

	FStateStreamInterpolateContext MidContext;
	MidContext.Factor = 0.5;

	FMatrix Blended;
	FBoxSphereBounds WorldBounds;
	InterpolateBoundedMatrix(MidContext, Blended, WorldBounds, From, To, FromLocalBounds.TransformBy(From), ToLocalBounds.TransformBy(To),
		FromLocalBounds, ToLocalBounds);

	// The blended world bounds alone would stay 3 wide
	FBoxSphereBounds LerpedBounds;
	StateStreamInterpolate(MidContext, LerpedBounds, FromLocalBounds.TransformBy(From), ToLocalBounds.TransformBy(To));
	CHECK(LerpedBounds.BoxExtent.X == 3.0);

	const FBox Box = WorldBounds.GetBox().ExpandBy(UE_KINDA_SMALL_NUMBER);
	for (const FBoxSphereBounds& LocalBounds : { FromLocalBounds, ToLocalBounds })
	{
		CHECK(Box.IsInsideOrOn(Blended.TransformPosition(LocalBounds.BoxExtent)));
		CHECK(Box.IsInsideOrOn(Blended.TransformPosition(-LocalBounds.BoxExtent)));
	}
	CHECK(WorldBounds.SphereRadius >= WorldBounds.BoxExtent.Size() - UE_KINDA_SMALL_NUMBER);

	// Unchanged geometry keeps the blended world bounds, the producer's tighter shape
	InterpolateBoundedMatrix(MidContext, Blended, WorldBounds, From, To, ToLocalBounds.TransformBy(From), ToLocalBounds.TransformBy(To),
		ToLocalBounds, ToLocalBounds);
	CHECK(WorldBounds.BoxExtent.X == 2.0);
}

TEST_CASE("StateStream::VectorLerpDoubleFactor", "[StateStream]")
{
	// Double-precision members (the primitive's attachment root position) blend with the double factor, as the matrix placing the same
	// primitive does: a float factor (0.50000001 rounds to 0.5) would leave them 0.1 unit apart at 1e7. Float members keep the float factor.
	using namespace UE::StateStream;

	FStateStreamInterpolateContext Context;
	Context.Factor = 0.50000001;
	REQUIRE(double(float(Context.Factor)) != Context.Factor);

	FVector Position;
	StateStreamInterpolate(Context, Position, FVector::ZeroVector, FVector(1.0e7, 0.0, 0.0));
	FMatrix Blended;
	StateStreamInterpolate(Context, Blended, FTranslationMatrix(FVector::ZeroVector), FTranslationMatrix(FVector(1.0e7, 0.0, 0.0)));
	CHECK(FMath::Abs(Position.X - Blended.GetOrigin().X) < 1.0e-6);

	double Value = 0.0;
	StateStreamInterpolate(Context, Value, 0.0, 1.0e7);
	CHECK(FMath::Abs(Value - 1.0e7 * Context.Factor) < 1.0e-6);

	FVector3f FloatPosition;
	StateStreamInterpolate(Context, FloatPosition, FVector3f::ZeroVector, FVector3f(2.0f, 0.0f, 0.0f));
	CHECK(FloatPosition.X == 1.0f);
}

TEST_CASE("StateStream::InterpolatedTransformLerp", "[StateStream]")
{
	// FInterpolatedTransform blends rigidly and gives back the matrix of the FTransform it came from
	using namespace UE::StateStream;

	const auto MakeTransform = [](const double YawDegrees, const FVector& Translation, const FVector& Scale)
	{
		return FTransform(FQuat(FVector(0.0, 0.0, 1.0), FMath::DegreesToRadians(YawDegrees)), Translation, Scale);
	};
	const auto IsNearMatrix = [](const FMatrix& A, const FMatrix& B, const double Tolerance)
	{
		for (int32 RowIndex = 0; RowIndex < 4; ++RowIndex)
		{
			for (int32 ColumnIndex = 0; ColumnIndex < 4; ++ColumnIndex)
			{
				if (!(FMath::Abs(A.M[RowIndex][ColumnIndex] - B.M[RowIndex][ColumnIndex]) <= Tolerance))
				{
					return false;
				}
			}
		}
		return true;
	};
	static_assert(sizeof(FInterpolatedTransform) < sizeof(FMatrix) / 2);

	// The matrix of a large-world, rotated, non-uniformly scaled transform: float rotation and scale, double translation
	{
		const FTransform Transform = FTransform(FQuat(FVector(1.0, 2.0, 3.0).GetSafeNormal(), 0.7), FVector(2.0e7, -3.0e6, 1234.5),
			FVector(1.5, 0.25, -2.0));
		const FMatrix Matrix = FInterpolatedTransform(Transform).ToMatrixWithScale();
		CHECK(IsNearMatrix(Matrix, Transform.ToMatrixWithScale(), 1.0e-5));
		CHECK(Matrix.M[3][0] == 2.0e7);
		CHECK(Matrix.M[3][1] == -3.0e6);
	}

	FStateStreamInterpolateContext MidContext;
	MidContext.Factor = 0.5;

	// Halfway between two yaws is the middle yaw, scale and translation halfway too: no shrink, at any delta
	{
		const FInterpolatedTransform From(MakeTransform(10.0, FVector(0.0, 0.0, 0.0), FVector(1.0, 1.0, 1.0)));
		const FInterpolatedTransform To(MakeTransform(130.0, FVector(10.0, 20.0, 30.0), FVector(3.0, 1.0, 1.0)));
		FInterpolatedTransform Out;
		StateStreamInterpolate(MidContext, Out, From, To);
		CHECK(IsNearMatrix(Out.ToMatrixWithScale(), MakeTransform(70.0, FVector(5.0, 10.0, 15.0), FVector(2.0, 1.0, 1.0)).ToMatrixWithScale(), 1.0e-5));
	}

	// -Q is the rotation of Q: the blend between them stays on it instead of turning a full circle
	{
		const FTransform Transform = MakeTransform(40.0, FVector(1.0, 2.0, 3.0), FVector::OneVector);
		const FInterpolatedTransform From(Transform);
		FInterpolatedTransform To(Transform);
		const FQuat Rotation = Transform.GetRotation();
		To.SetRotation(FQuat(-Rotation.X, -Rotation.Y, -Rotation.Z, -Rotation.W));
		CHECK(To.Rotation[3] * From.Rotation[3] < 0.0f);
		FInterpolatedTransform Out;
		StateStreamInterpolate(MidContext, Out, From, To);
		CHECK(IsNearMatrix(Out.ToMatrixWithScale(), Transform.ToMatrixWithScale(), 1.0e-6));
	}

	// The endpoints come back bit-identical
	{
		const FInterpolatedTransform From(MakeTransform(10.0, FVector(1.0, 2.0, 3.0), FVector(1.0, 2.0, 3.0)));
		const FInterpolatedTransform To(MakeTransform(50.0, FVector(4.0, 5.0, 6.0), FVector(2.0, 2.0, 2.0)));
		FStateStreamInterpolateContext EndpointContext;
		FInterpolatedTransform Out;
		EndpointContext.Factor = 0.0;
		StateStreamInterpolate(EndpointContext, Out, From, To);
		CHECK(Out == From);
		EndpointContext.Factor = 1.0;
		StateStreamInterpolate(EndpointContext, Out, From, To);
		CHECK(Out == To);
	}
}

TEST_CASE("StateStream::ParallelBoneInterpolation", "[StateStream]")
{
	// End-to-end correctness of the shipped design at production scale, through the REAL stream API:
	// 1000 entities x 128 FMatrix44f bones, linear-lerp component, with the task graph running so
	// ReplayComponent takes its ParallelFor branch (1000 blending > the 256 threshold). Every one
	// of the 128k blended values is verified exactly: translations are chosen so the factor-0.5 lerp
	// is representable (integers < 2^24), making == comparisons legitimate.
	using namespace UE::StateStream;

	constexpr int32 NumEntities = 1000;
	constexpr int32 NumBones = 128;

	const bool bStartedTaskGraph = !FTaskGraphInterface::IsRunning();
	if (bStartedTaskGraph)
	{
		InitTaskGraph(true /*bMultiThreaded*/);
	}

	{
		FPerfPipeline Pipeline;
		TArray<FPerfHandle> Handles;
		Handles.Reserve(NumEntities);

		const auto MakeBones = [](const int32 EntityIndex, const float Offset)
		{
			FPerfBonesLinearComponent Bones;
			Bones.Bones.Init(FMatrix44f::Identity, NumBones);
			for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
			{
				Bones.Bones[BoneIndex].M[3][0] = float(EntityIndex * NumBones + BoneIndex) + Offset;
			}
			return Bones;
		};

		// Tick 1 (t=100): spawn with the From pose
		Pipeline.BeginTick();
		for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
		{
			FPerfHandle Handle = Pipeline.Game().AddEntityData(FPerfEntity());
			Handle.SetComponentData(MakeBones(EntityIndex, 0.0f));
			Handles.Add(MoveTemp(Handle));
		}
		Pipeline.EndTick();

		// Tick 2 (t=200): every entity moves to the To pose (+100 on every translation), published via
		// the overwrite path - the exact-value verification below then also proves the overwrite
		// contract (no stale recycled data survives a full assign).
		Pipeline.BeginTick();
		for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
		{
			Handles[EntityIndex].OverwriteComponentData([&MakeBones, EntityIndex](FPerfBonesLinearComponent& Component) { Component.Bones = MakeBones(EntityIndex, 100.0f).Bones; });
		}
		Pipeline.EndTick();

		// Mid-frame render (t=150, factor 0.5): every bone must land exactly halfway, and the
		// untouched rotation part must stay identity.
		Pipeline.RenderMid();
		CHECK_EQUAL(Pipeline.Render().NumValidComponents<FPerfBonesLinearComponent>(), NumEntities);
		CHECK_EQUAL(Pipeline.Render().NumDirtyComponents<FPerfBonesLinearComponent>(), NumEntities);

		int32 MidMismatches = 0;
		for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
		{
			const FPerfBonesLinearComponent& Component =
				Pipeline.Render().GetComponentData<FPerfBonesLinearComponent>(Handles[EntityIndex].GetEntityIndex());
			if (Component.Bones.Num() != NumBones)
			{
				++MidMismatches;
				continue;
			}
			for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
			{
				const FMatrix44f& Bone = Component.Bones[BoneIndex];
				const float Expected = float(EntityIndex * NumBones + BoneIndex) + 50.0f;
				if (Bone.M[3][0] != Expected || Bone.M[0][0] != 1.0f || Bone.M[1][1] != 1.0f || Bone.M[3][1] != 0.0f)
				{
					++MidMismatches;
				}
			}
		}
		CHECK_EQUAL(MidMismatches, 0);
		Pipeline.GarbageCollect();

		// Exact-tick render (t=200): the endpoint path must reproduce the To pose exactly.
		Pipeline.RenderExact();
		int32 ExactMismatches = 0;
		for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
		{
			const FPerfBonesLinearComponent& Component =
				Pipeline.Render().GetComponentData<FPerfBonesLinearComponent>(Handles[EntityIndex].GetEntityIndex());
			for (int32 BoneIndex = 0; BoneIndex < Component.Bones.Num(); ++BoneIndex)
			{
				const float Expected = float(EntityIndex * NumBones + BoneIndex) + 100.0f;
				if (Component.Bones[BoneIndex].M[3][0] != Expected)
				{
					++ExactMismatches;
				}
			}
		}
		CHECK_EQUAL(ExactMismatches, 0);
		Pipeline.GarbageCollect();

		ReleaseHandles(Pipeline, Handles);
		Pipeline.Exit();
	}

	if (bStartedTaskGraph)
	{
		CleanupTaskGraph();
	}
}

TEST_CASE("StateStream::ConcurrentGameRenderStress", "[StateStream]")
{
	// The GT/RT concurrency contract under REAL threads: the test (game) thread produces ticks -
	// parallel per-entity overwrite publishes plus periodic entity churn - while a dedicated render
	// thread consumes them through the production hand-off (PublishProducerTicks on the game thread
	// -> ApplyPublishedTicks on the render thread, modeling the render command), runs the parallel
	// interpolation, reads every visible entity and garbage-collects. This exercises every documented
	// lock-free boundary at once: RT retirement watermark vs GT tick reclaim (ConsumedTickIndex), GT
	// accessor growth vs RT tick reads (bucket stability + GrowToNumConstructed), tick-chain writes
	// vs the RT window walk, and parallel writers inside one tick (claim lock, probes).
	//
	// Pose encoding makes corruption self-evident to the reader with no locks: per bone,
	// M[3][0] = tick that wrote it, M[3][1] = entity index, M[3][2] = bone index. Bones disagreeing
	// within one component = TORN read; wrong tick/entity/bone field = STALE or misrouted write.
	// Catch2 assertions are not thread-safe: the render thread only bumps atomic counters, which
	// the main thread checks after join.
	using namespace UE::StateStream;

	constexpr int32 BaseEntities = 480;
	constexpr int32 ChurnEntities = 64;   // rotating band deleted + respawned during the run
	constexpr int32 NumBones = 32;
	constexpr uint32 NumTicks = 300;
	constexpr uint32 ChurnPeriod = 8;
	constexpr uint32 MaxTicksAhead = 8;   // GT throttles so RT verifies most ticks

	const bool bStartedTaskGraph = !FTaskGraphInterface::IsRunning();
	if (bStartedTaskGraph)
	{
		InitTaskGraph(true /*bMultiThreaded*/);
	}

	for (const bool bExactTick : {true, false})
	{
		TEntityStateStream<FPerfEntity>* StateStreamPtr = new TEntityStateStream<FPerfEntity>();
		TEntityStateStream<FPerfEntity>& StateStream = *StateStreamPtr;
		TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
		FStateStreamManager& Manager = *ManagerPtr;
		Manager.RegisterStateStream<FTestProducerType>(StateStreamPtr);
		FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

		struct FTickHandoff
		{
			uint32 TickIndex = 0;
			double TickTime = 0.0;
			TArray<FPublishedProducerTick> Ticks;
		};
		TQueue<FTickHandoff, EQueueMode::Spsc> TickQueue;

		// Deferred production transport, modeled the way the render consumer does it: the producer
		// hands the batch over on ITS OWN thread, and the consuming thread decides when to apply it.
		// Overriding PublishProducerTicks is the whole extension point - the render-thread consumer
		// wraps the batch in a render command, this one drops it on an SPSC queue.
		class FHandoffStreamConsumer : public FStateStreamConsumer
		{
		public:
			using FStateStreamConsumer::FStateStreamConsumer;
			virtual ~FHandoffStreamConsumer() override { Shutdown(); }

			virtual void PublishProducerTicks(uint32 InLaneId, TArray<FPublishedProducerTick>&& Batch) override
			{
				// Called synchronously from EndProducerTick on the game thread, so the tick stamps set
				// just before that call are the ones this batch belongs to.
				Queue->Enqueue(FTickHandoff{PublishingTickIndex, PublishingTickTime, MoveTemp(Batch)});
			}

			/** Consuming thread: make a dequeued batch visible to interpolation. */
			void ApplyStreamConsumer(FTickHandoff& Handoff) { ApplyPublishedTicks(GetConsumerTypeId(), Handoff.Ticks); }

			TQueue<FTickHandoff, EQueueMode::Spsc>* Queue = nullptr;
			uint32 PublishingTickIndex = 0;
			double PublishingTickTime = 0.0;
		};

		FHandoffStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
		Consumer.Queue = &TickQueue;
		Consumer.AddStateStream(StateStreamPtr);
		std::atomic<uint32> RtConsumedTick{0};
		std::atomic<bool> bGtDone{false};
		std::atomic<int64> TornReads{0};
		std::atomic<int64> BadValues{0};
		std::atomic<int64> EntitiesVerified{0};
		std::atomic<uint32> FramesVerified{0};
		std::atomic<int32> BadPrints{0}; // diagnostic detail for the first few failures

		// Render thread: apply handoffs, interpolate at the newest received tick, verify, GC.
		FThread RenderThread(TEXT("StateStreamFakeRT"),
			[&TickQueue, &Consumer, &bGtDone, bExactTick, &StateStream, &BadValues, &TornReads, &BadPrints, &EntitiesVerified,
				&RtConsumedTick, &FramesVerified]()
		{
			while (true)
			{
				// Read before draining: GT sets it after its last enqueue, so seeing it means this drain gets every handoff.
				const bool bGameThreadDone = bGtDone.load(std::memory_order_acquire);
				FTickHandoff Handoff;
				bool bGotHandoff = false;
				while (TickQueue.Dequeue(Handoff))
				{
					Consumer.ApplyStreamConsumer(Handoff);
					bGotHandoff = true; // keep draining: render the newest available, like the engine
				}
				if (!bGotHandoff)
				{
					if (bGameThreadDone)
					{
						break;
					}
					FPlatformProcess::SleepNoStats(0.0001f);
					continue;
				}

				const uint32 Tick = Handoff.TickIndex;
				static thread_local uint32 PrevRenderedTick; // diagnostic: detect coalesced windows
				Consumer.BeginConsumerFrame(bExactTick ? Handoff.TickTime : (Handoff.TickTime - 50.0));

				Private::TEntityConsumerProxy<FPerfEntity>& Render = GetConsumerProxy(StateStream);
				Render.QueryFilteredEntities(Filter::Valid<FPerfBonesLinearComponent>,
					[&Render, Tick, bExactTick, &BadValues, &TornReads, &BadPrints, &EntitiesVerified](const TComponentIterator<FPerfEntity>& Iterator, bool, bool, bool)
					{
						const int32 EntityIndex = Iterator.GetEntityIndex();
						const FPerfBonesLinearComponent& Component = Render.GetComponentData<FPerfBonesLinearComponent>(EntityIndex);
						if (Component.Bones.Num() != NumBones)
						{
							++BadValues;
							return;
						}
						const float TickField = Component.Bones[0].M[3][0];
						bool bTorn = false;
						bool bBad = false;
						for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
						{
							const FMatrix44f& Bone = Component.Bones[BoneIndex];
							bTorn |= (Bone.M[3][0] != TickField);
							bBad |= (Bone.M[3][1] != float(EntityIndex) || Bone.M[3][2] != float(BoneIndex));
						}
						// Exact-tick renders must reproduce the rendered tick's write exactly. Mid-frame
						// blends two consecutive ticks (factor 0.5 -> Tick-0.5); entities without a
						// previous keyframe (creation frame, first tick) legitimately snap to Tick.
						// Just-deleted entities are BY DESIGN visited one final time in the window that
						// consumes their deletion, carrying their last-rendered data, which can be up
						// to MaxTicksAhead old when the render thread coalesced ticks. Their strong
						// invariants (no tearing, correct entity/bone fields) still apply above; only
						// the recency bound is relaxed.
						const bool bDeletedThisWindow = Render.HasEntityTag(UE::StateStream::Private::EEntityTagType::Deleted, EntityIndex);
						const bool bTickFieldOk = (TickField == float(Tick)) ||
							(!bExactTick && TickField == float(Tick) - 0.5f) ||
							(bDeletedThisWindow && TickField > 0.0f && TickField < float(Tick));
						bBad |= !bTickFieldOk;
						TornReads += bTorn ? 1 : 0;
						BadValues += bBad ? 1 : 0;
						if (bBad && BadPrints.fetch_add(1) < 8)
						{
							printf("  [BAD] mode=%s renderTick=%u prevRendered=%u entity=%d bones=%d tickField=%.2f entityField=%.2f boneField0=%.2f deleted=%d created=%d dirty=%d\n",
								bExactTick ? "exact" : "mid", Tick, PrevRenderedTick, EntityIndex, Component.Bones.Num(),
								Component.Bones.Num() > 0 ? Component.Bones[0].M[3][0] : -1.0f,
								Component.Bones.Num() > 0 ? Component.Bones[0].M[3][1] : -1.0f,
								Component.Bones.Num() > 0 ? Component.Bones[0].M[3][2] : -1.0f,
								Render.HasEntityTag(UE::StateStream::Private::EEntityTagType::Deleted, EntityIndex) ? 1 : 0,
								Render.HasEntityTag(UE::StateStream::Private::EEntityTagType::Created, EntityIndex) ? 1 : 0,
								Render.HasEntityTag(UE::StateStream::Private::EEntityTagType::Dirty, EntityIndex) ? 1 : 0);
						}
						++EntitiesVerified;
					});

				Consumer.EndConsumerFrame();
				RtConsumedTick.store(Tick, std::memory_order_release);
				PrevRenderedTick = Tick;
				++FramesVerified;
			}
		});

		// Game thread (this thread): produce ticks with parallel publishes and churn.
		TArray<FPerfHandle> Handles;
		Handles.Reserve(BaseEntities + ChurnEntities);

		for (uint32 Tick = 1; Tick <= NumTicks; ++Tick)
		{
			while (Tick - RtConsumedTick.load(std::memory_order_acquire) > MaxTicksAhead)
			{
				FPlatformProcess::SleepNoStats(0.0001f);
			}

			Producer.BeginProducerTick();
			if (Tick == 1)
			{
				for (int32 EntityIndex = 0; EntityIndex < BaseEntities + ChurnEntities; ++EntityIndex)
				{
					Handles.Add(GetProducerProxy(StateStream).AddEntityData(FPerfEntity()));
				}
			}
			else if (Tick % ChurnPeriod == 0)
			{
				// Churn the band: deletion tags + fresh entity ids. The game thread reuses the slots at a later
				// BeginProducerTick, once the render thread's retirement watermark passes the deleting tick,
				// while the render thread may still be reading its window.
				for (int32 HandleIndex = BaseEntities; HandleIndex < BaseEntities + ChurnEntities; ++HandleIndex)
				{
					Handles[HandleIndex].ReleaseEntityData();
					Handles[HandleIndex] = GetProducerProxy(StateStream).AddEntityData(FPerfEntity());
				}
			}

			// Parallel publish: every alive entity fully rewrites its pose via the overwrite path
			ParallelFor(Handles.Num(), [&Handles, Tick](const int32 HandleIndex)
			{
				// The test lane admits game-thread fan-out only, as the engine's parallel GT paths tag it.
				FTaskTagScope Scope(ETaskTag::EParallelGameThread);
				const int32 EntityIndex = int32(Handles[HandleIndex].GetEntityIndex());
				Handles[HandleIndex].OverwriteComponentData([Tick, EntityIndex](FPerfBonesLinearComponent& Component)
				{
					Component.Bones.SetNum(NumBones);
					for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
					{
						FMatrix44f& Bone = Component.Bones[BoneIndex];
						Bone = FMatrix44f::Identity;
						Bone.M[3][0] = float(Tick);
						Bone.M[3][1] = float(EntityIndex);
						Bone.M[3][2] = float(BoneIndex);
					}
				});
			});

			// Stamp before closing: EndProducerTick hands the batch to the consumer synchronously, and the
			// override reads these to label the handoff.
			Consumer.PublishingTickIndex = Tick;
			Consumer.PublishingTickTime = double(Tick) * 100.0;
			Producer.EndProducerTick(double(Tick) * 100.0);
		}

		bGtDone.store(true, std::memory_order_release);
		RenderThread.Join();

		Producer.BeginProducerTick();
		for (FPerfHandle& Handle : Handles)
		{
			Handle.ReleaseEntityData();
		}
		Producer.EndProducerTick(double(NumTicks + 1) * 100.0);

		CHECK_EQUAL(TornReads.load(), (int64)0);
		CHECK_EQUAL(BadValues.load(), (int64)0);
		// The throttle bounds GT to MaxTicksAhead of RT, so RT verifies at least every
		// MaxTicksAhead-th tick even when it coalesces maximally.
		CHECK(FramesVerified.load() >= NumTicks / (MaxTicksAhead * 2));
		CHECK(EntitiesVerified.load() >= (int64)BaseEntities * (NumTicks / (MaxTicksAhead * 2)));
		CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredEntities(), BaseEntities + ChurnEntities);
	}

	if (bStartedTaskGraph)
	{
		CleanupTaskGraph();
	}
}

TEST_CASE("StateStreamPerf::SteadyStateTick", "[StateStream][Perf][.]")
{
	printf("\n-- SteadyStateTick: per-phase cost vs entity count and dirty ratio (6 components/entity) --\n");
	printf("   Decision input: dirty=0%% isolates the fixed per-tick cost, which no longer grows with the entity count\n");
	for (const int32 NumEntities : {1000, 10000, 50000})
	{
		for (const int32 DirtyPercent : {0, 1, 10, 100})
		{
			RunSteadyStateCase(NumEntities, DirtyPercent);
		}
	}
}

TEST_CASE("StateStreamPerf::ScaleAndSeals", "[StateStream][Perf][.]")
{
	printf("\n-- ScaleAndSeals: cost and topology footprint vs entities, dirty ratio, seals/frame, consumers (6 components/entity) --\n");
	printf("   Decision input: dirty=0%% rows are the fixed per-tick cost, seals=4 the per-seal tax, held MB the bookkeeping besides component values\n");
	printf("   Needs several GB of memory for the 1000000-entity rows\n");
	for (const int32 NumEntities : {100000, 1000000})
	{
		for (const int32 DirtyPercent : {0, 1, 100})
		{
			for (const int32 NumSeals : {1, 4})
			{
				for (const int32 NumConsumers : {1, 4})
				{
					RunScaleAndSealsCase(NumEntities, DirtyPercent, NumSeals, NumConsumers);
				}
			}
		}
	}
}

TEST_CASE("StateStreamPerf::StalledConsumer", "[StateStream][Perf][.]")
{
	printf("\n-- StalledConsumer: one of two consumers stops collecting, then resumes --\n");
	printf("   Decision input: how soon the lane fuses, how long the other consumer is blocked, what memory it costs\n");
	for (const int32 NumSeals : {1, 4})
	{
		RunStalledConsumerCase(NumSeals);
	}
}

TEST_CASE("StateStreamPerf::InterpolationBreakdown", "[StateStream][Perf][.]")
{
	using namespace UE::StateStream;

	printf("\n-- InterpolationBreakdown: serial BeginConsumerFrame ceiling per component shape --\n");
	printf("   Decision input: mid-frame rows bound the ParallelFor win; exact-tick rows check the endpoint shortcut\n");

	const auto MakeTransform = [](const double Seed)
	{
		FPerfTransformComponent Transform;
		Transform.Matrix.M[3][0] = Seed;
		return Transform;
	};
	RunInterpolationCase<FPerfTransformComponent>("10000 matrix, all dirty, mid-frame", 10000, EInterpolationTiming::MidFrame, true, MakeTransform);
	RunInterpolationCase<FPerfTransformComponent>("10000 matrix, all dirty, exact-tick", 10000, EInterpolationTiming::ExactTick, true, MakeTransform);
	RunInterpolationCase<FPerfTransformComponent>("10000 matrix, none dirty, mid-frame", 10000, EInterpolationTiming::MidFrame, false, MakeTransform);

	const auto MakeBones = [](const double Seed)
	{
		FPerfBonesComponent Bones;
		Bones.Bones.Init(FMatrix44f::Identity, 128);
		Bones.Bones[0].M[3][0] = float(Seed);
		return Bones;
	};
	RunInterpolationCase<FPerfBonesComponent>("1000 bones[128], all dirty, mid-frame", 1000, EInterpolationTiming::MidFrame, true, MakeBones);
	RunInterpolationCase<FPerfBonesComponent>("1000 bones[128], all dirty, exact-tick", 1000, EInterpolationTiming::ExactTick, true, MakeBones);

	// The bar to clear: the legacy render-command path for the same pose volume (no interpolation).
	RunLegacyBaselineCase("1000 bones[128], legacy commands", 1000, 128);

	// Design candidate: decomposed (quat/pos/scale) storage - nlerp blend + one compose at consumption
	// instead of two decomposes per bone per frame. Compare (BeginConsumerFrame + ComposePose) against the
	// matrix rows above and against the legacy baseline.
	RunDecomposedBonesCase("1000 xform[128], all dirty, mid-frame", 1000, 128, EInterpolationTiming::MidFrame);
	RunDecomposedBonesCase("1000 xform[128], all dirty, exact-tick", 1000, 128, EInterpolationTiming::ExactTick);

	// FINAL candidate: same FMatrix44f format end to end, element-wise SIMD lerp (no decompose, no
	// compose, no consumer changes). Runs through the REAL stream, serial - the parallel multiplier
	// is measured in FusedPose. Accuracy is guarded by StateStream::LinearMatrixLerp.
	const auto MakeLinearBones = [](const double Seed)
	{
		FPerfBonesLinearComponent Bones;
		Bones.Bones.Init(FMatrix44f::Identity, 128);
		Bones.Bones[0].M[3][0] = float(Seed);
		return Bones;
	};
	RunInterpolationCase<FPerfBonesLinearComponent>("1000 linmat[128], all dirty, mid-frame", 1000, EInterpolationTiming::MidFrame, true, MakeLinearBones);
	RunInterpolationCase<FPerfBonesLinearComponent>("1000 linmat[128], all dirty, exact-tick", 1000, EInterpolationTiming::ExactTick, true, MakeLinearBones);
}

TEST_CASE("StateStreamPerf::FusedPose", "[StateStream][Perf][.]")
{
	using namespace UE::StateStream;

	// Prototype of the "no render store" consumer design: ApplyInterpolatedPose reads the TWO TICKS'
	// transform arrays directly and produces the consumer's matrices in one fused blend+compose pass.
	// No StateStream interpolation storage, no intermediate write/read - raw From/To buffers stand in
	// for the two game ticks' component arrays (per-entity contiguous, exactly like the real store).
	// Rows to compare against InterpolationBreakdown: matrix storage mid-frame (36ms), decomposed
	// two-pass (9.5ms), legacy bar (0.5ms). Target: sub-millisecond.
	printf("\n-- FusedPose: fused blend+compose straight from the two ticks (no-store consumer design) --\n");

	constexpr int32 NumEntities = 1000;
	constexpr int32 NumBones = 128;
	const float Factor = 0.5f;

	const bool bStartedTaskGraph = !FTaskGraphInterface::IsRunning();
	if (bStartedTaskGraph)
	{
		InitTaskGraph(true /*bMultiThreaded*/);
	}

	// Two ticks' poses per entity, in all candidate layouts, plus the composed output buffers.
	TArray<TArray<FPerfBoneTransform>> FromPacked, ToPacked;
	TArray<TArray<FTransform3f>> FromXf, ToXf;
	TArray<TArray<FMatrix44f>> FromMat, ToMat;
	TArray<TArray<FMatrix44f>> OutPoses;
	FromPacked.SetNum(NumEntities); ToPacked.SetNum(NumEntities);
	FromXf.SetNum(NumEntities); ToXf.SetNum(NumEntities);
	FromMat.SetNum(NumEntities); ToMat.SetNum(NumEntities);
	OutPoses.SetNum(NumEntities);
	for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
	{
		FromPacked[EntityIndex].SetNum(NumBones); ToPacked[EntityIndex].SetNum(NumBones);
		FromXf[EntityIndex].SetNum(NumBones); ToXf[EntityIndex].SetNum(NumBones);
		FromMat[EntityIndex].SetNum(NumBones); ToMat[EntityIndex].SetNum(NumBones);
		OutPoses[EntityIndex].SetNum(NumBones);
		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			const FQuat4f ToRotation(FVector3f(0.0f, 0.0f, 1.0f), 0.1f + 0.001f * float(BoneIndex));
			const FVector3f ToTranslation(float(BoneIndex), 1.0f, 2.0f);
			ToPacked[EntityIndex][BoneIndex].Rotation = ToRotation;
			ToPacked[EntityIndex][BoneIndex].Translation = ToTranslation;
			ToXf[EntityIndex][BoneIndex] = FTransform3f(ToRotation, ToTranslation, FVector3f::OneVector);
			FromXf[EntityIndex][BoneIndex] = FTransform3f::Identity;
			FromMat[EntityIndex][BoneIndex] = FromXf[EntityIndex][BoneIndex].ToMatrixWithScale();
			ToMat[EntityIndex][BoneIndex] = ToXf[EntityIndex][BoneIndex].ToMatrixWithScale();
		}
	}

	const auto BlendEntityPacked = [&FromPacked, &ToPacked, &OutPoses, Factor](const int32 EntityIndex)
	{
		const TArray<FPerfBoneTransform>& From = FromPacked[EntityIndex];
		const TArray<FPerfBoneTransform>& To = ToPacked[EntityIndex];
		TArray<FMatrix44f>& Out = OutPoses[EntityIndex];
		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			const FQuat4f Rotation = FQuat4f::FastLerp(From[BoneIndex].Rotation, To[BoneIndex].Rotation, Factor).GetNormalized();
			const FVector3f Translation = FMath::Lerp(From[BoneIndex].Translation, To[BoneIndex].Translation, Factor);
			const FVector3f Scale = FMath::Lerp(From[BoneIndex].Scale, To[BoneIndex].Scale, Factor);
			Out[BoneIndex] = FTransform3f(Rotation, Translation, Scale).ToMatrixWithScale();
		}
	};

	const auto BlendEntityVectorized = [&FromXf, &ToXf, &OutPoses, Factor](const int32 EntityIndex)
	{
		const TArray<FTransform3f>& From = FromXf[EntityIndex];
		const TArray<FTransform3f>& To = ToXf[EntityIndex];
		TArray<FMatrix44f>& Out = OutPoses[EntityIndex];
		FTransform3f Blended;
		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			Blended.Blend(From[BoneIndex], To[BoneIndex], Factor);
			Out[BoneIndex] = Blended.ToMatrixWithScale();
		}
	};

	const auto ComposeEntityOnly = [&ToXf, &OutPoses](const int32 EntityIndex)
	{
		const TArray<FTransform3f>& To = ToXf[EntityIndex];
		TArray<FMatrix44f>& Out = OutPoses[EntityIndex];
		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			Out[BoneIndex] = To[BoneIndex].ToMatrixWithScale();
		}
	};

	// FINAL kernel (now the production StateStreamInterpolateLinear): matrices in, matrices out,
	// element-wise SIMD lerp - no decompose, no compose. The math ceiling for the shipped design.
	FStateStreamInterpolateContext LinearContext;
	LinearContext.Factor = Factor;
	const auto BlendEntityLinearMatrix = [&LinearContext, &OutPoses, &FromMat, &ToMat](const int32 EntityIndex)
	{
		StateStreamInterpolateLinear(LinearContext, OutPoses[EntityIndex], FromMat[EntityIndex], ToMat[EntityIndex]);
	};

	// Each variant runs the full 128k-bone pass once per measured frame.
	const auto Measure = [](const char* Config, const char* Phase, const bool bParallel, const auto& BlendEntity)
	{
		FPhaseSamples Samples;
		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			const double Seconds = FPerfPipeline::Time([bParallel, &BlendEntity]
			{
				if (bParallel)
				{
					ParallelFor(NumEntities, [&BlendEntity](const int32 EntityIndex) { BlendEntity(EntityIndex); });
				}
				else
				{
					for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
					{
						BlendEntity(EntityIndex);
					}
				}
			});
			if (FrameIndex >= GWarmupFrames)
			{
				Samples.Add(Seconds);
			}
		}
		Samples.PrintRow("FusedPose", Config, Phase);
	};

	Measure("1000x128, packed40 scalar", "Blend+Compose", false, BlendEntityPacked);
	Measure("1000x128, FTransform3f simd", "Blend+Compose", false, BlendEntityVectorized);
	Measure("1000x128, FTransform3f simd", "ComposeOnly", false, ComposeEntityOnly);
	Measure("1000x128, linear simd matrix", "Blend", false, BlendEntityLinearMatrix);
	Measure("1000x128, packed40 scalar, parallel", "Blend+Compose", true, BlendEntityPacked);
	Measure("1000x128, FTransform3f simd, parallel", "Blend+Compose", true, BlendEntityVectorized);
	Measure("1000x128, FTransform3f simd, parallel", "ComposeOnly", true, ComposeEntityOnly);
	Measure("1000x128, linear simd matrix, parallel", "Blend", true, BlendEntityLinearMatrix);

	CHECK(OutPoses.Last().Last().M[3][0] != 0.0f);

	if (bStartedTaskGraph)
	{
		CleanupTaskGraph();
	}
}

TEST_CASE("StateStreamPerf::LegacyComparison", "[StateStream][Perf][.]")
{
	// THE acceptance test for "pose streaming must cost no more than the legacy path": the same
	// 1000x128 bone volume pushed GT->RT every frame by both designs, ending in the same consumable
	// per-mesh matrix arrays, with one TOTAL row per design.
	//   legacy commands   - payload copy (GT) + apply copy (RT). Snap-only: it CANNOT interpolate.
	//     (Generous to legacy: the real path also pays per-command queue dispatch, unmodeled here.)
	//   statestream rows  - real API end to end: BeginTick/publish/EndTick (GT) + parallel
	//     BeginConsumerFrame + consumer read-out (the ApplyInterpolatedPose copy) + GC, task graph running.
	//     exact-tick = like-for-like with legacy (no blending); mid-frame = paying for the
	//     interpolation feature legacy doesn't have.
	using namespace UE::StateStream;

	printf("\n-- LegacyComparison: full path totals, 1000 meshes x 128 bones, every frame --\n");

	constexpr int32 NumMeshes = 1000;
	constexpr int32 NumBones = 128;

	const bool bStartedTaskGraph = !FTaskGraphInterface::IsRunning();
	if (bStartedTaskGraph)
	{
		InitTaskGraph(true /*bMultiThreaded*/);
	}

	TArray<FMatrix44f> SourcePose;
	SourcePose.Init(FMatrix44f::Identity, NumBones);
	double WriteCounter = 1.0;

	// Every variant's GT phase is charged for COMPOSING the pose (production composes in all paths:
	// legacy into its own array before the command capture, zero-copy publish straight into the slot).
	// Charging it consistently is what makes the transfer costs comparable.
	const auto ComposePoseInto = [NumBones = NumBones](TArray<FMatrix44f>& OutBones, const float Value)
	{
		OutBones.SetNum(NumBones);
		for (int32 BoneIndex = 0; BoneIndex < NumBones; ++BoneIndex)
		{
			FMatrix44f& Bone = OutBones[BoneIndex];
			Bone = FMatrix44f::Identity;
			Bone.M[3][0] = Value;
		}
	};

	constexpr double PoseMB = double(NumMeshes) * NumBones * sizeof(FMatrix44f) / (1024.0 * 1024.0); // one full copy set

	// Legacy render-command path
	{
		const double BaselineMB = UsedPhysicalMB();
		double PeakMB = BaselineMB;
		TArray<TArray<FMatrix44f>> MeshObjectPoses;
		MeshObjectPoses.SetNum(NumMeshes);
		for (TArray<FMatrix44f>& Pose : MeshObjectPoses)
		{
			Pose.SetNum(NumBones);
		}
		// Pooled per-mesh payloads (the real path pools FDynamicSkelMeshObjectData), composed into
		// on GT, copied out of on RT.
		TArray<TArray<FMatrix44f>> MeshPayloads;
		MeshPayloads.SetNum(NumMeshes);

		FPhaseSamples EnqueueSamples, ApplySamples, TotalSamples;
		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			WriteCounter += 1.0;

			const double FrameStartSeconds = FPlatformTime::Seconds();
			// GT: per mesh, compose the pose into its payload (this is the command capture's data)
			for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
			{
				ComposePoseInto(MeshPayloads[MeshIndex], float(WriteCounter));
			}
			const double ApplyStartSeconds = FPlatformTime::Seconds();
			const double EnqueueSeconds = ApplyStartSeconds - FrameStartSeconds;
			// RT: command execution copies each payload into the mesh object's staging array
			for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
			{
				MeshObjectPoses[MeshIndex] = MeshPayloads[MeshIndex];
			}
			const double ApplySeconds = FPlatformTime::Seconds() - ApplyStartSeconds;
			const double TotalSeconds = FPlatformTime::Seconds() - FrameStartSeconds;

			if (FrameIndex >= GWarmupFrames)
			{
				EnqueueSamples.Add(EnqueueSeconds);
				ApplySamples.Add(ApplySeconds);
				TotalSamples.Add(TotalSeconds);
			}
			PeakMB = FMath::Max(PeakMB, UsedPhysicalMB());
		}
		CHECK(MeshObjectPoses.Last()[0].M[3][0] != 0.0f);

		EnqueueSamples.PrintRow("LegacyComparison", "legacy commands (snap only)", "GT compose");
		ApplySamples.PrintRow("LegacyComparison", "legacy commands (snap only)", "RT apply copy");
		TotalSamples.PrintRow("LegacyComparison", "legacy commands (snap only)", "TOTAL");
		printf("  %-22s | %-38s | MEMORY           | process peak delta %7.1f MB | modeled: dest %.1f MB + pooled payload %.1f MB\n",
			"LegacyComparison", "legacy commands (snap only)", PeakMB - BaselineMB, PoseMB, PoseMB);
	}

	// StateStream path: real API, production parallel interpolation, consumer read-out
	enum class EPublishMode
	{
		Copy,     // compose into a pooled payload, copy-assign into the slot (today's shelf handoff)
		Swap,     // compose into a pooled payload, Swap arrays with the slot: zero alloc, zero transfer
		Compose,  // compose straight into the slot (I2 end state): the producer writes stream memory
	};

	const auto RunStreamVariant = [&SourcePose, &WriteCounter, &ComposePoseInto](const char* Config, const EInterpolationTiming Timing, const EPublishMode PublishMode)
	{
		const double BaselineMB = UsedPhysicalMB();
		double PeakMB = BaselineMB;

		FPerfPipeline Pipeline;
		TArray<FPerfHandle> Handles;
		Handles.Reserve(NumMeshes);

		Pipeline.BeginTick();
		for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
		{
			FPerfHandle Handle = Pipeline.Game().AddEntityData(FPerfEntity());
			FPerfBonesLinearComponent Bones;
			Bones.Bones = SourcePose;
			Handle.SetComponentData(MoveTemp(Bones));
			Handles.Add(MoveTemp(Handle));
		}
		Pipeline.EndTick();

		// Consumer destination - stands in for the pose ApplyInterpolatedPose hands to the updater.
		TArray<TArray<FMatrix44f>> ConsumedPoses;
		ConsumedPoses.SetNum(NumMeshes);

		// Pooled producer payload for the Copy/Swap publish modes (production pools its dynamic data).
		TArray<FMatrix44f> ComposeScratch;

		FPhaseSamples PublishSamples, BlendSamples, ConsumeSamples, ViewSamples, TotalSamples;
		float ViewSinkTotal = 0.0f;
		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			SourcePose[0].M[3][0] = float(WriteCounter += 1.0);

			const double FrameStartSeconds = FPlatformTime::Seconds();
			Pipeline.BeginTick();

			// Every mode is charged the same per-mesh pose COMPOSE (as production is); they differ only
			// in how the composed data reaches the stream slot.
			const double PublishStartSeconds = FPlatformTime::Seconds();
			switch (PublishMode)
			{
			case EPublishMode::Copy:
				// Today's shelf handoff: compose into the pooled payload, ONE copy into the slot's
				// warm recycled capacity (no payload temp, no allocation).
				for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
				{
					ComposePoseInto(ComposeScratch, float(WriteCounter));
					Handles[MeshIndex].OverwriteComponentData([&ComposeScratch](FPerfBonesLinearComponent& Component) { Component.Bones = ComposeScratch; });
				}
				break;
			case EPublishMode::Swap:
				// Swap-publish: compose into the pooled payload, SWAP buffers with the slot; the
				// producer gets the slot's previous buffer back as next frame's scratch. Zero
				// allocation, zero transfer memcpy, and the producer never writes stream memory.
				for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
				{
					ComposePoseInto(ComposeScratch, float(WriteCounter));
					Handles[MeshIndex].OverwriteComponentData([&ComposeScratch](FPerfBonesLinearComponent& Component) { Swap(Component.Bones, ComposeScratch); });
				}
				break;
			case EPublishMode::Compose:
				// I2 end state (zero-copy publish): the producer composes straight into the stream
				// slot, so the compose write IS the publish.
				for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
				{
					Handles[MeshIndex].OverwriteComponentData([&ComposePoseInto, WriteCounter](FPerfBonesLinearComponent& Component) { ComposePoseInto(Component.Bones, float(WriteCounter)); });
				}
				break;
			}
			const double PublishSeconds = FPlatformTime::Seconds() - PublishStartSeconds;

			Pipeline.EndTick();
			const double BlendSeconds = (Timing == EInterpolationTiming::MidFrame) ? Pipeline.RenderMid() : Pipeline.RenderExact();

			const double ConsumeStartSeconds = FPlatformTime::Seconds();
			for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
			{
				ConsumedPoses[MeshIndex] =
					Pipeline.Render().GetComponentData<FPerfBonesLinearComponent>(Handles[MeshIndex].GetEntityIndex()).Bones;
			}
			const double ConsumeSeconds = FPlatformTime::Seconds() - ConsumeStartSeconds;

			// I3 preview (NOT in TOTAL): consume by reference instead of copying, what the shelf's
			// ApplyInterpolatedPose costs once FSkeletalMeshInterpolatedPose carries views. Read before the
			// GC so the views stay inside the consumer frame that keeps the store alive.
			const double ViewStartSeconds = FPlatformTime::Seconds();
			float ViewSink = 0.0f;
			for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
			{
				ViewSink += Pipeline.Render().GetComponentData<FPerfBonesLinearComponent>(Handles[MeshIndex].GetEntityIndex()).Bones[0].M[3][0];
			}
			const double ViewSeconds = FPlatformTime::Seconds() - ViewStartSeconds;
			ViewSinkTotal += ViewSink;

			Pipeline.GarbageCollect();
			const double TotalSeconds = FPlatformTime::Seconds() - FrameStartSeconds - ViewSeconds; // incl. ticks + GC

			if (FrameIndex >= GWarmupFrames)
			{
				PublishSamples.Add(PublishSeconds);
				BlendSamples.Add(BlendSeconds);
				ConsumeSamples.Add(ConsumeSeconds);
				ViewSamples.Add(ViewSeconds);
				TotalSamples.Add(TotalSeconds);
			}
			PeakMB = FMath::Max(PeakMB, UsedPhysicalMB());
		}
		CHECK_EQUAL(Pipeline.Render().NumValidComponents<FPerfBonesLinearComponent>(), NumMeshes);
		CHECK(ConsumedPoses.Last()[0].M[3][0] != 0.0f);
		CHECK(ViewSinkTotal != 0.0f);

		PublishSamples.PrintRow("LegacyComparison", Config, "GT publish");
		BlendSamples.PrintRow("LegacyComparison", Config, "RT BeginConsumerFrame");
		ConsumeSamples.PrintRow("LegacyComparison", Config, "RT consume copy");
		ViewSamples.PrintRow("LegacyComparison", Config, "consume view(I3)");
		TotalSamples.PrintRow("LegacyComparison", Config, "TOTAL");

		// Live pose copies held by the stream in steady state: game store (per-tick history slots,
		// superseded ones freed as ticks retire) + render store (the interpolated set), each slot
		// carrying one full bone array. The consumer destination is common to both designs.
		const int32 GameSlots = Pipeline.Game().NumStoredComponents<FPerfBonesLinearComponent>();
		const int32 RenderSlots = Pipeline.Render().NumStoredComponents<FPerfBonesLinearComponent>();
		printf("  %-22s | %-38s | MEMORY           | process peak delta %7.1f MB | modeled: %d game + %d render slots = %.1f MB payload | ticks %u\n",
			"LegacyComparison", Config, PeakMB - BaselineMB,
			GameSlots, RenderSlots, double(GameSlots + RenderSlots) * NumBones * sizeof(FMatrix44f) / (1024.0 * 1024.0),
			Pipeline.Game().NumProducerTicks());

		ReleaseHandles(Pipeline, Handles);
		Pipeline.Exit();
	};

	RunStreamVariant("statestream, exact, copy pub", EInterpolationTiming::ExactTick, EPublishMode::Copy);
	RunStreamVariant("statestream, exact, swap pub", EInterpolationTiming::ExactTick, EPublishMode::Swap);
	RunStreamVariant("statestream, exact, compose pub", EInterpolationTiming::ExactTick, EPublishMode::Compose);
	RunStreamVariant("statestream, mid, copy pub", EInterpolationTiming::MidFrame, EPublishMode::Copy);
	RunStreamVariant("statestream, mid, swap pub", EInterpolationTiming::MidFrame, EPublishMode::Swap);
	RunStreamVariant("statestream, mid, compose pub", EInterpolationTiming::MidFrame, EPublishMode::Compose);

	if (bStartedTaskGraph)
	{
		CleanupTaskGraph();
	}
}

TEST_CASE("StateStreamPerf::SparseComponent", "[StateStream][Perf][.]")
{
	printf("\n-- SparseComponent: heavy component on 1%% of entities vs the same work with no crowd --\n");
	printf("   Decision input: the BeginConsumerFrame delta between the rows is the crowd-scan tax (transient dense list?)\n");
	RunSparseCase("500 heavy bones[64], no crowd", 500, 500, 64);
	RunSparseCase("500 heavy bones[64] in 50000 crowd", 50000, 500, 64);
}

static void RunSpawnChurnCase(const int32 BaseEntities, const int32 ChurnPerFrame)
{
	constexpr int32 ColdFrames = GWarmupFrames;
	constexpr int32 TotalFrames = ColdFrames + GMeasuredFrames;

	FPerfPipeline Pipeline;
	TArray<FPerfHandle> Handles;
	Handles.Reserve(BaseEntities + TotalFrames * ChurnPerFrame);

	double WriteCounter = 1.0;

	Pipeline.BeginTick();
	for (int32 EntityIndex = 0; EntityIndex < BaseEntities; ++EntityIndex)
	{
		Handles.Add(SpawnFullEntity(Pipeline, WriteCounter += 1.0));
	}
	Pipeline.EndTick();

	const double StartMB = UsedPhysicalMB();
	double PeakMB = StartMB;

	struct FChurnWindow
	{
		FPhaseSamples BeginTick, Churn, EndTick, Interpolate, GarbageCollect;
	};
	FChurnWindow Windows[2]; // [0] = cold pools (first frames), [1] = steady state

	int32 Head = 0; // oldest live handle: deletions consume from the front, spawns append
	for (int32 FrameIndex = 0; FrameIndex < TotalFrames; ++FrameIndex)
	{
		FChurnWindow& Window = Windows[FrameIndex < ColdFrames ? 0 : 1];

		Window.BeginTick.Add(Pipeline.BeginTick());

		const double ChurnStartSeconds = FPlatformTime::Seconds();
		for (int32 ChurnIndex = 0; ChurnIndex < ChurnPerFrame; ++ChurnIndex)
		{
			Handles[Head++].ReleaseEntityData();
			Handles.Add(SpawnFullEntity(Pipeline, WriteCounter += 1.0));
		}
		Window.Churn.Add(FPlatformTime::Seconds() - ChurnStartSeconds);

		Window.EndTick.Add(Pipeline.EndTick());
		Window.Interpolate.Add(Pipeline.RenderMid());
		Window.GarbageCollect.Add(Pipeline.GarbageCollect());

		PeakMB = FMath::Max(PeakMB, UsedPhysicalMB());
	}

	// Drain: a few churn-free frames rendered on the newest tick retire every pending deletion,
	// so the live count must settle back to exactly the base population.
	for (int32 DrainIndex = 0; DrainIndex < 4; ++DrainIndex)
	{
		Pipeline.BeginTick();
		Pipeline.EndTick();
		Pipeline.RenderExact();
		Pipeline.GarbageCollect();
	}
	CHECK_EQUAL(Pipeline.Game().NumStoredEntities(), BaseEntities);

	char WindowConfigs[2][64];
	snprintf(WindowConfigs[0], sizeof(WindowConfigs[0]), "%d base, %d churn/frame, cold pools", BaseEntities, ChurnPerFrame);
	snprintf(WindowConfigs[1], sizeof(WindowConfigs[1]), "%d base, %d churn/frame, steady", BaseEntities, ChurnPerFrame);
	for (int32 WindowIndex = 0; WindowIndex < 2; ++WindowIndex)
	{
		FChurnWindow& Window = Windows[WindowIndex];
		Window.BeginTick.PrintRow("SpawnChurn", WindowConfigs[WindowIndex], "BeginProducerTick");
		Window.Churn.PrintRow("SpawnChurn", WindowConfigs[WindowIndex], "Spawn+Delete");
		Window.EndTick.PrintRow("SpawnChurn", WindowConfigs[WindowIndex], "EndProducerTick");
		Window.Interpolate.PrintRow("SpawnChurn", WindowConfigs[WindowIndex], "BeginConsumerFrame");
		Window.GarbageCollect.PrintRow("SpawnChurn", WindowConfigs[WindowIndex], "EndConsumerFrame");
	}
	printf("  %-22s | %-38s | memory start %8.1f MB  end %8.1f MB  peak %8.1f MB | index high-water %d\n",
		"SpawnChurn", WindowConfigs[1], StartMB, UsedPhysicalMB(), PeakMB, Pipeline.Render().GetValidItems().Num());

	ReleaseHandles(Pipeline, Handles);
	Pipeline.Exit();
}

TEST_CASE("StateStreamPerf::SpawnChurn", "[StateStream][Perf][.]")
{
	printf("\n-- SpawnChurn: spawns + deletes per frame over an entity base --\n");
	printf("   Decision input: cold-vs-steady delta shows tick-pool effectiveness; memory shows chunk recycling\n");
	RunSpawnChurnCase(10000, 1000);
	RunSpawnChurnCase(100000, 1000);
	RunSpawnChurnCase(1000000, 10000);
}

TEST_CASE("StateStreamPerf::QueryFilter", "[StateStream][Perf][.]")
{
	using namespace UE::StateStream;
	using namespace UE::StateStream::Filter;

	printf("\n-- QueryFilter: per-query evaluation cost at 50000 entities (2 sources, 10%% dirty, 1%% tagged) --\n");

	constexpr int32 NumEntities = 50000;
	constexpr int32 NumDirtyPerFrame = NumEntities / 10;
	constexpr int32 NumTaggedPerFrame = NumEntities / 100;

	FPerfPipeline Pipeline;
	TArray<FPerfHandle> Handles;
	Handles.Reserve(NumEntities);

	// Alternate sources; FSmall0 on everyone, FSmall1 on every other entity.
	Pipeline.BeginTick();
	for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
	{
		FPerfHandle Handle = (EntityIndex % 2 == 0)
			? Pipeline.Game().AddEntityData<FPerfSourceA>(FPerfEntity())
			: Pipeline.Game().AddEntityData<FPerfSourceB>(FPerfEntity());
		Handle.SetComponentData(FSmall0());
		if (EntityIndex % 2 == 0)
		{
			Handle.SetComponentData(FSmall1());
		}
		Handles.Add(MoveTemp(Handle));
	}
	Pipeline.EndTick();

	FPhaseSamples ValidSamples, DirtySamples, SourceSamples, TaggedSamples, ComposedSamples;
	int64 VisitedTotal = 0;
	float WriteValue = 0.0f;

	for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
	{
		Pipeline.BeginTick();
		for (int32 DirtyIndex = 0; DirtyIndex < NumDirtyPerFrame; ++DirtyIndex)
		{
			FSmall0 Small;
			Small.Value = (WriteValue += 1.0f);
			Handles[DirtyIndex].SetComponentData(MoveTemp(Small));
		}
		for (int32 TagIndex = 0; TagIndex < NumTaggedPerFrame; ++TagIndex)
		{
			Handles[TagIndex].TriggerTagData<FPerfHotTag>();
		}
		Pipeline.EndTick();
		Pipeline.RenderMid();

		// Queries run between interpolation and GC, matching the production consumer order.
		int64 FrameVisited = 0;
		const auto CountVisit = [&FrameVisited](const TComponentIterator<FPerfEntity>&, bool, bool, bool) { ++FrameVisited; };

		const double ValidSeconds = FPerfPipeline::Time([&Pipeline, &CountVisit]
			{ Pipeline.Render().QueryFilteredEntities(Valid<FSmall0>, CountVisit); });
		const double DirtySeconds = FPerfPipeline::Time([&Pipeline, &CountVisit]
			{ Pipeline.Render().QueryFilteredEntities(Dirty<FSmall0>, CountVisit); });
		const double SourceSeconds = FPerfPipeline::Time([&Pipeline, &CountVisit]
			{ Pipeline.Render().QueryFilteredEntities(Source<FPerfSourceA>, CountVisit); });
		const double TaggedSeconds = FPerfPipeline::Time([&Pipeline, &CountVisit]
			{ Pipeline.Render().QueryFilteredEntities(Tagged<FPerfHotTag>, CountVisit); });
		const double ComposedSeconds = FPerfPipeline::Time([&Pipeline, &CountVisit]
			{ Pipeline.Render().QueryFilteredEntities((Dirty<FSmall0> || Valid<FSmall1>) && Source<FPerfSourceA>, CountVisit); });

		VisitedTotal += FrameVisited;
		Pipeline.GarbageCollect();

		if (FrameIndex >= GWarmupFrames)
		{
			ValidSamples.Add(ValidSeconds);
			DirtySamples.Add(DirtySeconds);
			SourceSamples.Add(SourceSeconds);
			TaggedSamples.Add(TaggedSeconds);
			ComposedSamples.Add(ComposedSeconds);
		}
	}

	CHECK_EQUAL(Pipeline.Render().NumValidComponents<FSmall0>(), NumEntities);
	CHECK(VisitedTotal > 0);

	char Config[64];
	snprintf(Config, sizeof(Config), "%d entities", NumEntities);
	ValidSamples.PrintRow("QueryFilter", Config, "Valid<C>");
	DirtySamples.PrintRow("QueryFilter", Config, "Dirty<C>");
	SourceSamples.PrintRow("QueryFilter", Config, "Source<S>");
	TaggedSamples.PrintRow("QueryFilter", Config, "Tagged<T>");
	ComposedSamples.PrintRow("QueryFilter", Config, "(D||V)&&Source");

	ReleaseHandles(Pipeline, Handles);
	Pipeline.Exit();
}

namespace
{
	////////////////////////////////////////////////////////////////////////////////////////////////////
	// BatchWrites
	////////////////////////////////////////////////////////////////////////////////////////////////////

	using FPerfEntityId = TStateStreamEntityId<FPerfEntity>;

	/** Every entity's transform written each frame, by handle or by id batch */
	void RunBatchWritesCase(const int32 NumEntities, const bool bBatched, const int32 NumWriters)
	{
		FPerfPipeline Pipeline;
		TArray<FPerfHandle> Handles;
		TArray<FPerfEntityId> EntityIds;
		Pipeline.BeginTick();
		if (bBatched)
		{
			EntityIds.SetNum(NumEntities);
			Pipeline.StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), [](const int32) { return FPerfEntity(); });
			Pipeline.StateStream.OverwriteComponentBatch<FPerfTransformComponent>(EntityIds, [](const int32 IdIndex, FPerfTransformComponent& Transform)
			{
				Transform.Matrix = FMatrix::Identity;
				Transform.Matrix.M[3][0] = double(IdIndex);
			});
		}
		else
		{
			Handles.Reserve(NumEntities);
			for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
			{
				FPerfHandle& Handle = Handles.Add_GetRef(Pipeline.Game().AddEntityData(FPerfEntity()));
				FPerfTransformComponent Transform;
				Transform.Matrix.M[3][0] = double(EntityIndex);
				Handle.SetComponentData(MoveTemp(Transform));
			}
		}
		Pipeline.EndTick();

		const auto WriteSlice = [&Pipeline, &Handles, &EntityIds, bBatched](const int32 Begin, const int32 End, const double Seed)
		{
			if (bBatched)
			{
				Pipeline.StateStream.OverwriteComponentBatch<FPerfTransformComponent>(TConstArrayView<FPerfEntityId>(EntityIds.GetData() + Begin, End - Begin),
					[Seed, Begin](const int32 IdIndex, FPerfTransformComponent& Transform)
					{
						Transform.Matrix = FMatrix::Identity;
						Transform.Matrix.M[3][0] = Seed + double(Begin + IdIndex);
					});
			}
			else
			{
				for (int32 HandleIndex = Begin; HandleIndex < End; ++HandleIndex)
				{
					FPerfTransformComponent Transform;
					Transform.Matrix.M[3][0] = Seed + double(HandleIndex);
					Handles[HandleIndex].SetComponentData(MoveTemp(Transform));
				}
			}
		};

		FPhaseSamples WriteSamples;
		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames / 2; ++FrameIndex)
		{
			Pipeline.BeginTick();
			const double Seed = double(FrameIndex) * double(NumEntities);
			const double StartSeconds = FPlatformTime::Seconds();
			if (NumWriters == 1)
			{
				WriteSlice(0, NumEntities, Seed);
			}
			else
			{
				TArray<TUniquePtr<FThread>> Writers;
				for (int32 WriterIndex = 0; WriterIndex < NumWriters; ++WriterIndex)
				{
					const int32 Begin = NumEntities / NumWriters * WriterIndex;
					const int32 End = (WriterIndex + 1 == NumWriters) ? NumEntities : Begin + NumEntities / NumWriters;
					Writers.Add(MakeUnique<FThread>(TEXT("StateStreamPerfWriter"), [&WriteSlice, Begin, End, Seed]()
					{
						FTaskTagScope WriterScope(ETaskTag::EParallelGameThread);
						WriteSlice(Begin, End, Seed);
					}));
				}
				for (TUniquePtr<FThread>& Writer : Writers)
				{
					Writer->Join();
				}
			}
			const double WriteSeconds = FPlatformTime::Seconds() - StartSeconds;
			Pipeline.EndTick();
			Pipeline.RenderExact();
			Pipeline.GarbageCollect();
			if (FrameIndex >= GWarmupFrames)
			{
				WriteSamples.Add(WriteSeconds);
			}
		}

		char Config[64];
		snprintf(Config, sizeof(Config), "%d ent, %s, %d writer%s", NumEntities, bBatched ? "id batch" : "handles", NumWriters, NumWriters > 1 ? "s" : "");
		WriteSamples.PrintRow("BatchWrites", Config, "Transform writes");
		if (bBatched)
		{
			Pipeline.BeginTick();
			Pipeline.StateStream.ReleaseEntityBatch(EntityIds);
			Pipeline.EndTick();
		}
		ReleaseHandles(Pipeline, Handles);
		Pipeline.Exit();
	}
}

namespace
{
	void RunBatchSpawnCase(const int32 NumEntities, const bool bBatched)
	{
		FPhaseSamples SpawnSamples;
		for (int32 RunIndex = 0; RunIndex < 6; ++RunIndex)
		{
			FPerfPipeline Pipeline;
			TArray<FPerfHandle> Handles;
			TArray<FPerfEntityId> EntityIds;
			Handles.Reserve(bBatched ? 0 : NumEntities);
			EntityIds.SetNum(bBatched ? NumEntities : 0);
			Pipeline.BeginTick();
			const double StartSeconds = FPlatformTime::Seconds();
			if (bBatched)
			{
				Pipeline.StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), [](const int32) { return FPerfEntity(); });
			}
			else
			{
				for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
				{
					Handles.Add(Pipeline.Game().AddEntityData(FPerfEntity()));
				}
			}
			const double SpawnSeconds = FPlatformTime::Seconds() - StartSeconds;
			Pipeline.EndTick();
			if (RunIndex > 0)
			{
				SpawnSamples.Add(SpawnSeconds);
			}
			Pipeline.BeginTick();
			Pipeline.StateStream.ReleaseEntityBatch(EntityIds);
			Pipeline.EndTick();
			ReleaseHandles(Pipeline, Handles);
			Pipeline.Exit();
		}

		char Config[64];
		snprintf(Config, sizeof(Config), "%d ent, %s", NumEntities, bBatched ? "id batch" : "handles");
		SpawnSamples.PrintRow("BatchWrites", Config, "Spawn entities");
	}
}

namespace
{
	////////////////////////////////////////////////////////////////////////////////////////////////////
	// MassChunks
	////////////////////////////////////////////////////////////////////////////////////////////////////

	/** Entities in Mass-like chunks of ids: created, partly written each frame, then released a chunk at a time, by
	 *  per-entity handles or by id batches */
	void RunMassChunksCase(const int32 NumEntities, const int32 DirtyPercent, const bool bBatched)
	{
		constexpr int32 ChunkSize = 1024;
		const int32 NumChunks = NumEntities / ChunkSize;
		TArray<int32> DirtyRows;
		const int32 DirtyStep = FMath::Max(100 / FMath::Max(DirtyPercent, 1), 1);
		for (int32 Row = 0; Row < ChunkSize; Row += DirtyStep)
		{
			DirtyRows.Add(Row);
		}

		FPerfPipeline Pipeline;
		TArray<FPerfEntityId> EntityIds;
		TArray<FPerfHandle> Handles;
		if (bBatched)
		{
			EntityIds.SetNum(NumEntities);
		}
		else
		{
			Handles.Reserve(NumEntities);
		}
		const auto ChunkIds = [&EntityIds](const int32 ChunkIndex)
		{
			return TArrayView<FPerfEntityId>(EntityIds.GetData() + ChunkIndex * ChunkSize, ChunkSize);
		};

		Pipeline.BeginTick();
		double StartSeconds = FPlatformTime::Seconds();
		for (int32 ChunkIndex = 0; ChunkIndex < NumChunks; ++ChunkIndex)
		{
			if (bBatched)
			{
				Pipeline.StateStream.AddEntityBatch(ChunkIds(ChunkIndex), [](const int32) { return FPerfEntity(); });
				Pipeline.StateStream.OverwriteComponentBatch<FPerfTransformComponent>(ChunkIds(ChunkIndex), [](const int32 Row, FPerfTransformComponent& Transform)
				{
					Transform.Matrix = FMatrix::Identity;
					Transform.Matrix.M[3][0] = double(Row);
				});
			}
			else
			{
				for (int32 Row = 0; Row < ChunkSize; ++Row)
				{
					FPerfHandle& Handle = Handles.Add_GetRef(Pipeline.Game().AddEntityData(FPerfEntity()));
					FPerfTransformComponent Transform;
					Transform.Matrix.M[3][0] = double(Row);
					Handle.SetComponentData(MoveTemp(Transform));
				}
			}
		}
		const double CreateSeconds = FPlatformTime::Seconds() - StartSeconds;
		Pipeline.EndTick();
		Pipeline.RenderExact();
		Pipeline.GarbageCollect();

		FPhaseSamples WriteSamples;
		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames / 2; ++FrameIndex)
		{
			Pipeline.BeginTick();
			const double Seed = double(FrameIndex) * double(NumEntities);
			StartSeconds = FPlatformTime::Seconds();
			for (int32 ChunkIndex = 0; ChunkIndex < NumChunks; ++ChunkIndex)
			{
				if (bBatched)
				{
					Pipeline.StateStream.OverwriteComponentBatch<FPerfTransformComponent>(ChunkIds(ChunkIndex), DirtyRows,
						[Seed](const int32 Row, FPerfTransformComponent& Transform)
						{
							Transform.Matrix = FMatrix::Identity;
							Transform.Matrix.M[3][0] = Seed + double(Row);
						});
				}
				else
				{
					for (const int32 Row : DirtyRows)
					{
						FPerfTransformComponent Transform;
						Transform.Matrix.M[3][0] = Seed + double(Row);
						Handles[ChunkIndex * ChunkSize + Row].SetComponentData(MoveTemp(Transform));
					}
				}
			}
			const double WriteSeconds = FPlatformTime::Seconds() - StartSeconds;
			Pipeline.EndTick();
			Pipeline.RenderExact();
			Pipeline.GarbageCollect();
			if (FrameIndex >= GWarmupFrames)
			{
				WriteSamples.Add(WriteSeconds);
			}
		}

		Pipeline.BeginTick();
		StartSeconds = FPlatformTime::Seconds();
		for (int32 ChunkIndex = 0; ChunkIndex < NumChunks; ++ChunkIndex)
		{
			if (bBatched)
			{
				Pipeline.StateStream.ReleaseEntityBatch(ChunkIds(ChunkIndex));
			}
			else
			{
				for (int32 Row = 0; Row < ChunkSize; ++Row)
				{
					Handles[ChunkIndex * ChunkSize + Row].ReleaseEntityData();
				}
			}
		}
		const double ReleaseSeconds = FPlatformTime::Seconds() - StartSeconds;
		Pipeline.EndTick();
		Pipeline.Exit();

		char Config[64];
		snprintf(Config, sizeof(Config), "%d ent, %d%% written, %s", NumEntities, DirtyPercent, bBatched ? "id batches" : "handles");
		printf("  %-22s | %-38s | create %8.3f ms | release %8.3f ms\n", "MassChunks", Config, CreateSeconds * 1000.0, ReleaseSeconds * 1000.0);
		WriteSamples.PrintRow("MassChunks", Config, "Chunk writes");
	}
}

TEST_CASE("StateStreamPerf::MassChunks", "[StateStream][Perf][.]")
{
	printf("\n-- MassChunks: entities in chunks of 1024 ids, created with a transform, part written each frame, released --\n");
	printf("   Decision input: what Mass gains from id batches over per-entity handles (create, selected writes, release)\n");
	for (const int32 NumEntities : {102400, 1024000})
	{
		for (const int32 DirtyPercent : {10, 100})
		{
			RunMassChunksCase(NumEntities, DirtyPercent, false);
			RunMassChunksCase(NumEntities, DirtyPercent, true);
		}
	}
}

TEST_CASE("StateStreamPerf::BatchWrites", "[StateStream][Perf][.]")
{
	printf("\n-- BatchWrites: entities spawned, then one FMatrix transform written on each, by handle or by id batch --\n");
	printf("   Decision input: what the id batch API saves per write, and how writers scale (a 4-thread write includes starting the threads)\n");
	for (const int32 NumEntities : {100000, 1000000})
	{
		RunBatchSpawnCase(NumEntities, false);
		RunBatchSpawnCase(NumEntities, true);
		for (const int32 NumWriters : {1, 4})
		{
			RunBatchWritesCase(NumEntities, false, NumWriters);
			RunBatchWritesCase(NumEntities, true, NumWriters);
		}
	}
}

namespace
{
	////////////////////////////////////////////////////////////////////////////////////////////////////
	// TransformShapes
	////////////////////////////////////////////////////////////////////////////////////////////////////

	/** The rotations entities alternate between from frame to frame, computed once so the writes measure only the copy */
	struct FShapeRotations
	{
		explicit FShapeRotations(const int32 NumEntities)
		{
			for (int32 Parity = 0; Parity < 2; ++Parity)
			{
				Rotations[Parity].Reserve(NumEntities);
				for (int32 EntityIndex = 0; EntityIndex < NumEntities; ++EntityIndex)
				{
					Rotations[Parity].Add(FQuat(FVector(0.0, 0.0, 1.0), double(Parity) * 0.05 + double(EntityIndex) * 1.0e-6));
				}
			}
		}
		TArray<FQuat> Rotations[2];
	};

	/** The transform of an entity on a frame: producers start from FTransform (component transforms) */
	FTransform MakeShapeTransform(const FShapeRotations& ShapeRotations, const int32 EntityIndex, const int32 FrameIndex)
	{
		return FTransform(ShapeRotations.Rotations[FrameIndex & 1][EntityIndex], FVector(double(EntityIndex), double(FrameIndex), 0.0), FVector(1.0, 1.0, 2.0));
	}

	/** Every entity's transform written each frame, by batch, as ComponentType: the write (from FTransform), a frame
	 *  between two ticks, a frame on a tick, and reading every entity's value back as the FMatrix rendering needs */
	template<typename ComponentType, typename SetFunctionType, typename ToMatrixFunctionType>
	void RunTransformShapeCase(const char* ShapeName, const int32 NumEntities, const SetFunctionType& SetTransform, const ToMatrixFunctionType& ToMatrix)
	{
		FPerfPipeline Pipeline;
		TArray<FPerfEntityId> EntityIds;
		EntityIds.SetNum(NumEntities);
		const FShapeRotations ShapeRotations(NumEntities);
		const auto WriteAll = [&Pipeline, &EntityIds, &SetTransform, &ShapeRotations](const int32 FrameIndex)
		{
			Pipeline.StateStream.OverwriteComponentBatch<ComponentType>(EntityIds,
				[&SetTransform, &ShapeRotations, FrameIndex](const int32 IdIndex, ComponentType& Component)
				{
					SetTransform(Component, MakeShapeTransform(ShapeRotations, IdIndex, FrameIndex));
				});
		};

		Pipeline.BeginTick();
		Pipeline.StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), [](const int32) { return FPerfEntity(); });
		WriteAll(0);
		Pipeline.EndTick();
		Pipeline.RenderExact();
		Pipeline.GarbageCollect();

		TArray<int32> EntityIndices;
		EntityIndices.Reserve(NumEntities);
		for (const FPerfEntityId& EntityId : EntityIds)
		{
			EntityIndices.Add(EntityId.GetEntityIndex());
		}

		FPhaseSamples WriteSamples, MidFrameSamples, OnTickSamples, ToMatrixSamples;
		double Checksum = 0.0;
		for (int32 FrameIndex = 1; FrameIndex <= GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			const bool bIsMeasured = FrameIndex > GWarmupFrames;
			Pipeline.BeginTick();
			const double WriteSeconds = FPerfPipeline::Time([&WriteAll, FrameIndex] { WriteAll(FrameIndex); });
			Pipeline.EndTick();

			// Alternating, so each kind of frame blends one tick's worth of changes
			const bool bIsMidFrame = (FrameIndex % 2) == 0;
			const double FrameSeconds = bIsMidFrame ? Pipeline.RenderMid() : Pipeline.RenderExact();
			const double ToMatrixSeconds = FPerfPipeline::Time([&Pipeline, &EntityIndices, &ToMatrix, &Checksum]
			{
				const Private::TEntityConsumerProxy<FPerfEntity>& Render = Pipeline.Render();
				for (const int32 EntityIndex : EntityIndices)
				{
					Checksum += ToMatrix(Render.GetComponentData<ComponentType>(EntityIndex)).M[3][0];
				}
			});
			Pipeline.GarbageCollect();
			if (bIsMeasured)
			{
				WriteSamples.Add(WriteSeconds);
				(bIsMidFrame ? MidFrameSamples : OnTickSamples).Add(FrameSeconds);
				ToMatrixSamples.Add(ToMatrixSeconds);
			}
		}
		CHECK(Checksum != 0.0);

		char Config[64];
		snprintf(Config, sizeof(Config), "%d ent, %s (%d B)", NumEntities, ShapeName, int32(sizeof(ComponentType)));
		WriteSamples.PrintRow("TransformShapes", Config, "Batch writes");
		MidFrameSamples.PrintRow("TransformShapes", Config, "Mid-frame");
		OnTickSamples.PrintRow("TransformShapes", Config, "On-tick frame");
		ToMatrixSamples.PrintRow("TransformShapes", Config, "Read as FMatrix");
		Pipeline.BeginTick();
		Pipeline.StateStream.ReleaseEntityBatch(EntityIds);
		Pipeline.EndTick();
		Pipeline.Exit();
	}
}

TEST_CASE("StateStreamPerf::TransformShapes", "[StateStream][Perf][.]")
{
	printf("\n-- TransformShapes: one transform component on every entity, written each frame: FMatrix vs FInterpolatedTransform --\n");
	printf("   Decision input: what the compact blendable transform saves on writes and blends, against rebuilding the matrix on read\n");
	for (const int32 NumEntities : {100000, 1000000})
	{
		RunTransformShapeCase<FPerfTransformComponent>("FMatrix", NumEntities,
			[](FPerfTransformComponent& Component, const FTransform& Transform) { Component.Matrix = Transform.ToMatrixWithScale(); },
			[](const FPerfTransformComponent& Component) -> const FMatrix& { return Component.Matrix; });
		RunTransformShapeCase<FPerfCompactTransformComponent>("FInterpolatedTransform", NumEntities,
			[](FPerfCompactTransformComponent& Component, const FTransform& Transform) { Component.Transform = FInterpolatedTransform(Transform); },
			[](const FPerfCompactTransformComponent& Component) { return Component.Transform.ToMatrixWithScale(); });
	}
}

namespace
{
	////////////////////////////////////////////////////////////////////////////////////////////////////
	// ReadPaths
	////////////////////////////////////////////////////////////////////////////////////////////////////

	/** A consumer with the entity walks, taking the default gate like a consumer binding nothing */
	class FPerfQueryConsumer
	:	public FStateStreamConsumer
	,	public TEntityConsumerQueries<FPerfQueryConsumer>
	{
	public:
		using FStateStreamConsumer::FStateStreamConsumer;
	};
}

TEST_CASE("StateStreamPerf::ReadPaths", "[StateStream][Perf][.]")
{
	printf("\n-- ReadPaths: every entity's transform written each frame, then read back on the consumer by each read API --\n");
	printf("   Decision input: the per-entity cost of reading values, against the frame that produced them\n");
	for (const int32 NumEntities : {100000, 1000000})
	{
		TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
		TEntityStateStream<FPerfEntity>* StateStreamPtr = new TEntityStateStream<FPerfEntity>();
		TEntityStateStream<FPerfEntity>& StateStream = *StateStreamPtr;
		ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
		TUniquePtr<FStateStreamProducer> Producer = MakeUnique<FStateStreamProducer>(ManagerPtr, FTestProducerType());
		FPerfQueryConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
		Consumer.AddStateStream(StateStreamPtr);

		TArray<FPerfEntityId> EntityIds;
		EntityIds.SetNum(NumEntities);
		Producer->BeginProducerTick();
		StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), [](const int32) { return FPerfEntity(); });
		Producer->EndProducerTick(100);
		TArray<int32> EntityIndices;
		EntityIndices.Reserve(NumEntities);
		for (const FPerfEntityId& EntityId : EntityIds)
		{
			EntityIndices.Add(EntityId.GetEntityIndex());
		}

		FPhaseSamples FrameSamples, ProxyReadSamples, ExtractSamples, WalkSamples;
		double Checksum = 0.0;
		for (int32 FrameIndex = 2; FrameIndex <= GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			Producer->BeginProducerTick();
			StateStream.OverwriteComponentBatch<FPerfTransformComponent>(EntityIds, [FrameIndex](const int32 IdIndex, FPerfTransformComponent& Component)
			{
				Component.Matrix = FMatrix::Identity;
				Component.Matrix.M[3][0] = double(IdIndex + FrameIndex);
			});
			Producer->EndProducerTick(FrameIndex * 100);

			const double FrameSeconds = FPerfPipeline::Time([&Consumer, FrameIndex] { Consumer.BeginConsumerFrame(FrameIndex * 100 - 50); });
			const Private::TEntityConsumerProxy<FPerfEntity>& Render = GetConsumerProxy(StateStream);
			const double ProxyReadSeconds = FPerfPipeline::Time([&Render, &EntityIndices, &Checksum]
			{
				for (const int32 EntityIndex : EntityIndices)
				{
					Checksum += Render.GetComponentData<FPerfTransformComponent>(EntityIndex).Matrix.M[3][0];
				}
			});
			const double ExtractSeconds = FPerfPipeline::Time([&Consumer, &EntityIndices, &Checksum]
			{
				FPerfTransformComponent Component;
				for (const int32 EntityIndex : EntityIndices)
				{
					if (Consumer.ExtractComponentData<FPerfEntity>(EntityIndex, Component))
					{
						Checksum += Component.Matrix.M[3][0];
					}
				}
			});
			const double WalkSeconds = FPerfPipeline::Time([&Consumer, &Checksum]
			{
				Consumer.ForeachDirtyComponents([&Checksum](const FPerfTransformComponent& Component, const TEntityConsumerContext<FPerfEntity>&)
				{
					Checksum += Component.Matrix.M[3][0];
				});
			});
			Consumer.EndConsumerFrame();
			if (FrameIndex > GWarmupFrames)
			{
				FrameSamples.Add(FrameSeconds);
				ProxyReadSamples.Add(ProxyReadSeconds);
				ExtractSamples.Add(ExtractSeconds);
				WalkSamples.Add(WalkSeconds);
			}
		}
		CHECK(Checksum != 0.0);

		char Config[64];
		snprintf(Config, sizeof(Config), "%d ent, FMatrix, mid-frame", NumEntities);
		FrameSamples.PrintRow("ReadPaths", Config, "BeginConsumerFrame");
		ProxyReadSamples.PrintRow("ReadPaths", Config, "Proxy GetComponentData");
		ExtractSamples.PrintRow("ReadPaths", Config, "ExtractComponentData");
		WalkSamples.PrintRow("ReadPaths", Config, "ForeachDirtyComponents");

		Producer->BeginProducerTick();
		StateStream.ReleaseEntityBatch(EntityIds);
		Producer->EndProducerTick((GWarmupFrames + GMeasuredFrames + 1) * 100);
		Consumer.RemoveStateStream(StateStreamPtr);
		Producer.Reset();
	}
}

TEST_CASE("StateStreamPerf::TransformBlendAccuracy", "[StateStream][Perf][.]")
{
	printf("\n-- TransformBlendAccuracy: each transform blend against the exact one (slerped rotation, lerped scale and translation) --\n");
	printf("   Decision input: worst error over the blend, as the distance a point 100 units from the origin lands from where it should,\n");
	printf("   and the worst axis-length error (shrink); scale (1, 2, 0.5), rotation about (1, 2, 3)\n");

	const FVector RotationAxis = FVector(1.0, 2.0, 3.0).GetSafeNormal();
	const FVector Scale(1.0, 2.0, 0.5);
	struct FBlendError
	{
		double MaxPointError = 0.0;
		double MaxAxisLengthError = 0.0;
		void Add(const FMatrix& Blended, const FTransform& Reference)
		{
			const FMatrix ReferenceMatrix = Reference.ToMatrixWithScale();
			const FVector TestPoints[] = { FVector(100.0, 0.0, 0.0), FVector(0.0, 100.0, 0.0), FVector(0.0, 0.0, 100.0) };
			for (const FVector& Point : TestPoints)
			{
				MaxPointError = FMath::Max(MaxPointError, (Blended.TransformPosition(Point) - ReferenceMatrix.TransformPosition(Point)).Size());
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const double Length = Blended.GetScaledAxis(EAxis::Type(Axis + 1)).Size();
				const double ReferenceLength = ReferenceMatrix.GetScaledAxis(EAxis::Type(Axis + 1)).Size();
				MaxAxisLengthError = FMath::Max(MaxAxisLengthError, FMath::Abs(Length - ReferenceLength) / ReferenceLength);
			}
		}
	};

	for (const double DeltaDegrees : {2.0, 5.0, 11.0, 20.0, 45.0, 90.0, 150.0})
	{
		const FQuat FromRotation(FVector(0.0, 0.0, 1.0), FMath::DegreesToRadians(30.0));
		const FQuat ToRotation = FQuat(RotationAxis, FMath::DegreesToRadians(DeltaDegrees)) * FromRotation;
		const FTransform From(FromRotation, FVector(1000.0, 2000.0, 3000.0), Scale);
		const FTransform To(ToRotation, FVector(1010.0, 2020.0, 3030.0), Scale);

		FBlendError MatrixError, Matrix44fError, CompactError;
		for (int32 Step = 1; Step < 20; ++Step)
		{
			FStateStreamInterpolateContext Context;
			Context.Factor = double(Step) / 20.0;
			const FTransform Reference(FQuat::Slerp(FromRotation, ToRotation, Context.Factor),
				FMath::Lerp(From.GetTranslation(), To.GetTranslation(), Context.Factor), Scale);

			FMatrix BlendedMatrix;
			StateStreamInterpolate(Context, BlendedMatrix, From.ToMatrixWithScale(), To.ToMatrixWithScale());
			MatrixError.Add(BlendedMatrix, Reference);

			FMatrix44f BlendedMatrix44f;
			StateStreamInterpolate(Context, BlendedMatrix44f, FMatrix44f(From.ToMatrixWithScale()), FMatrix44f(To.ToMatrixWithScale()));
			Matrix44fError.Add(FMatrix(BlendedMatrix44f), Reference);

			FInterpolatedTransform BlendedCompact;
			StateStreamInterpolate(Context, BlendedCompact, FInterpolatedTransform(From), FInterpolatedTransform(To));
			CompactError.Add(BlendedCompact.ToMatrixWithScale(), Reference);
		}

		printf("  %-22s | delta %5.0f deg | FMatrix adaptive   point %10.6f  axis length %8.5f%%\n", "TransformBlendAccuracy", DeltaDegrees,
			MatrixError.MaxPointError, MatrixError.MaxAxisLengthError * 100.0);
		printf("  %-22s | delta %5.0f deg | FMatrix44f adaptive point %10.6f  axis length %8.5f%%\n", "TransformBlendAccuracy", DeltaDegrees,
			Matrix44fError.MaxPointError, Matrix44fError.MaxAxisLengthError * 100.0);
		printf("  %-22s | delta %5.0f deg | FInterpolatedTransform point %10.6f  axis length %8.5f%%\n", "TransformBlendAccuracy", DeltaDegrees,
			CompactError.MaxPointError, CompactError.MaxAxisLengthError * 100.0);
	}
}

namespace
{
	////////////////////////////////////////////////////////////////////////////////////////////////////
	// ProducerTick
	////////////////////////////////////////////////////////////////////////////////////////////////////

	/** Part of 1M entities written each tick, by id batch, a 56-byte FInterpolatedTransform each, from NumWriters task
	 *  graph workers: the writes, the close copying the written values into the tick (on workers too), and the whole
	 *  producer tick */
	void RunProducerTickCase(const int32 DirtyPercent, const bool bShuffled, const int32 NumWriters)
	{
		constexpr int32 NumEntities = 1000000;
		FPerfPipeline Pipeline;
		TArray<FPerfEntityId> EntityIds;
		EntityIds.SetNum(NumEntities);
		Pipeline.BeginTick();
		Pipeline.StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), [](const int32) { return FPerfEntity(); });
		Pipeline.StateStream.OverwriteComponentBatch<FPerfCompactTransformComponent>(EntityIds, [](const int32, FPerfCompactTransformComponent& Component)
		{
			Component.Transform = FInterpolatedTransform(FTransform::Identity);
		});
		Pipeline.EndTick();
		Pipeline.RenderExact();
		Pipeline.GarbageCollect();

		// Every Nth entity, in id order or shuffled
		TArray<FPerfEntityId> WrittenIds;
		for (int32 IdIndex = 0; IdIndex < NumEntities; IdIndex += 100 / DirtyPercent)
		{
			WrittenIds.Add(EntityIds[IdIndex]);
		}
		if (bShuffled)
		{
			FRandomStream Random(1234);
			for (int32 IdIndex = WrittenIds.Num() - 1; IdIndex > 0; --IdIndex)
			{
				WrittenIds.Swap(IdIndex, Random.RandRange(0, IdIndex));
			}
		}
		const FInterpolatedTransform Transforms[2] = {
			FInterpolatedTransform(FTransform(FQuat(FVector(0.0, 0.0, 1.0), 0.0), FVector(1.0, 2.0, 3.0))),
			FInterpolatedTransform(FTransform(FQuat(FVector(0.0, 0.0, 1.0), 0.05), FVector(4.0, 5.0, 6.0)))};
		const auto WriteSlice = [&Pipeline, &WrittenIds, &Transforms](const int32 Begin, const int32 End, const int32 FrameIndex)
		{
			Pipeline.StateStream.OverwriteComponentBatch<FPerfCompactTransformComponent>(TConstArrayView<FPerfEntityId>(WrittenIds.GetData() + Begin, End - Begin),
				[&Transforms, FrameIndex](const int32, FPerfCompactTransformComponent& Component)
				{
					Component.Transform = Transforms[FrameIndex & 1];
				});
		};

		FPhaseSamples WriteSamples, CloseSamples, TickSamples;
		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			const double OpenSeconds = Pipeline.BeginTick();
			const double WriteSeconds = FPerfPipeline::Time([&]
			{
				const int32 SliceSize = (WrittenIds.Num() + NumWriters - 1) / NumWriters;
				ParallelFor(NumWriters, [&WriteSlice, &WrittenIds, SliceSize, FrameIndex](const int32 WriterIndex)
				{
					// The game's parallel work writes to the producer like this
					FTaskTagScope WriterScope(ETaskTag::EParallelGameThread);
					WriteSlice(WriterIndex * SliceSize, FMath::Min(WrittenIds.Num(), (WriterIndex + 1) * SliceSize), FrameIndex);
				}, NumWriters == 1 ? EParallelForFlags::ForceSingleThread : EParallelForFlags::None);
			});
			const double CloseSeconds = Pipeline.EndTick();
			Pipeline.RenderExact();
			Pipeline.GarbageCollect();
			if (FrameIndex >= GWarmupFrames)
			{
				WriteSamples.Add(WriteSeconds);
				CloseSamples.Add(CloseSeconds);
				TickSamples.Add(OpenSeconds + WriteSeconds + CloseSeconds);
			}
		}

		char Config[64];
		snprintf(Config, sizeof(Config), "%3d%% %s, %d writer%s", DirtyPercent, bShuffled ? "shuffled" : "in order", NumWriters, NumWriters > 1 ? "s" : "");
		WriteSamples.PrintRow("ProducerTick", Config, "writes");
		CloseSamples.PrintRow("ProducerTick", Config, "close");
		TickSamples.PrintRow("ProducerTick", Config, "producer tick");

		Pipeline.BeginTick();
		Pipeline.StateStream.ReleaseEntityBatch(TArrayView<FPerfEntityId>(EntityIds));
		Pipeline.EndTick();
		Pipeline.Exit();
	}
}

TEST_CASE("StateStreamPerf::ProducerTick", "[StateStream][Perf][.]")
{
	printf("\n-- ProducerTick: 1M entities, a 56-byte transform written by id batch on 1 or 8 workers, the close on workers --\n");
	const bool bStartedTaskGraph = !FTaskGraphInterface::IsRunning();
	if (bStartedTaskGraph)
	{
		InitTaskGraph(true /*bMultiThreaded*/);
	}
	for (const int32 DirtyPercent : {100, 10, 1})
	{
		for (const bool bShuffled : {false, true})
		{
			for (const int32 NumWriters : {1, 8})
			{
				RunProducerTickCase(DirtyPercent, bShuffled, NumWriters);
			}
		}
	}
	if (bStartedTaskGraph)
	{
		CleanupTaskGraph();
	}
}

namespace
{
	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Retirement
	////////////////////////////////////////////////////////////////////////////////////////////////////

	/** 1M entities spawned with a 56-byte FInterpolatedTransform (every page written whole), then every Nth written each tick:
	 *  retirement's cost when the producer opens a tick, as the spawn tick retires and then steadily, and the Base values held */
	void RunRetirementCase(const int32 DirtyPercent)
	{
		constexpr int32 NumEntities = 1000000;
		FPerfPipeline Pipeline;
		TArray<FPerfEntityId> EntityIds;
		EntityIds.SetNum(NumEntities);
		Pipeline.BeginTick();
		Pipeline.StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), [](const int32) { return FPerfEntity(); });
		Pipeline.StateStream.OverwriteComponentBatch<FPerfCompactTransformComponent>(EntityIds, [](const int32, FPerfCompactTransformComponent& Component)
		{
			Component.Transform = FInterpolatedTransform(FTransform::Identity);
		});
		Pipeline.EndTick();
		Pipeline.RenderExact();
		Pipeline.GarbageCollect();

		TArray<FPerfEntityId> WrittenIds;
		for (int32 IdIndex = 0; DirtyPercent > 0 && IdIndex < NumEntities; IdIndex += 100 / DirtyPercent)
		{
			WrittenIds.Add(EntityIds[IdIndex]);
		}
		FPhaseSamples OpenSamples;
		double SpawnRetireSeconds = 0.0;
		for (int32 FrameIndex = 0; FrameIndex < GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			// The first opens retire the spawn tick, once the consumer moved past it
			const double OpenSeconds = Pipeline.BeginTick();
			if (FrameIndex < GWarmupFrames)
			{
				SpawnRetireSeconds = FMath::Max(SpawnRetireSeconds, OpenSeconds);
			}
			else
			{
				OpenSamples.Add(OpenSeconds);
			}
			Pipeline.StateStream.OverwriteComponentBatch<FPerfCompactTransformComponent>(WrittenIds, [FrameIndex](const int32 IdIndex, FPerfCompactTransformComponent& Component)
			{
				Component.Transform.Translation = FVector(double(IdIndex), double(FrameIndex), 0.0);
			});
			Pipeline.EndTick();
			Pipeline.RenderExact();
			Pipeline.GarbageCollect();
		}

		char Config[64];
		snprintf(Config, sizeof(Config), "%3d%% written per tick after the spawn", DirtyPercent);
		OpenSamples.PrintRow("Retirement", Config, "steady open");
		const double BaseMB = double(Pipeline.Game().template GetComponentArray<FPerfCompactTransformComponent>()->GetMemorySize()) / (1024.0 * 1024.0);
		printf("  %-22s | %-38s | spawn tick retired in %.3f ms | component stores %.1f MB\n", "Retirement", Config, SpawnRetireSeconds * 1000.0, BaseMB);

		Pipeline.BeginTick();
		Pipeline.StateStream.ReleaseEntityBatch(TArrayView<FPerfEntityId>(EntityIds));
		Pipeline.EndTick();
		Pipeline.Exit();
	}
}

TEST_CASE("StateStreamPerf::Retirement", "[StateStream][Perf][.]")
{
	printf("\n-- Retirement: 1M entities spawned (pages written whole), then part written each tick; retirement runs as the producer opens a tick --\n");
	for (const int32 DirtyPercent : {0, 1, 10, 100})
	{
		RunRetirementCase(DirtyPercent);
	}
}

namespace
{
	////////////////////////////////////////////////////////////////////////////////////////////////////
	// FewMoving
	////////////////////////////////////////////////////////////////////////////////////////////////////

	/** Where the moving entities are: picked at random, in one run of ids, or picked at random and created dynamic, so their ids
	 *  are in value pages of their own (see EEntityMobility) */
	enum class EMoverLayout : uint8
	{
		Scattered,
		OneRun,
		Dynamic,
	};

	/** A static world of 1M 56-byte transforms in which a few move every tick: each phase of a frame and the bytes held, against
	 *  the floor of doing only the moving entities' work */
	void RunFewMovingCase(const int32 NumMoving, const EMoverLayout Layout)
	{
		constexpr int32 NumEntities = 1000000;
		FPerfPipeline Pipeline;
		TArray<FPerfEntityId> EntityIds;
		EntityIds.SetNum(NumEntities);

		// The movers' rows, picked before the spawn: dynamic ones are created apart from the static entities
		TArray<int32> MovingRows;
		TBitArray<> MovingBits(false, NumEntities);
		FRandomStream Random(1234);
		const int32 RunStart = NumEntities / 3;
		for (int32 MovingIndex = 0; MovingIndex < NumMoving; ++MovingIndex)
		{
			const int32 Row = Layout == EMoverLayout::OneRun ? RunStart + MovingIndex : Random.RandHelper(NumEntities);
			MovingRows.Add(Row);
			MovingBits[Row] = true;
		}

		Pipeline.BeginTick();
		const auto MakeEntity = [](const int32) { return FPerfEntity(); };
		if (Layout == EMoverLayout::Dynamic)
		{
			TArray<int32> StaticRows;
			TArray<int32> DynamicRows;
			for (int32 Row = 0; Row < NumEntities; ++Row)
			{
				(MovingBits[Row] ? DynamicRows : StaticRows).Add(Row);
			}
			Pipeline.StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), StaticRows, MakeEntity, 0, EEntityMobility::Static);
			Pipeline.StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), DynamicRows, MakeEntity, 0, EEntityMobility::Dynamic);
		}
		else
		{
			Pipeline.StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), MakeEntity);
		}
		Pipeline.StateStream.OverwriteComponentBatch<FPerfCompactTransformComponent>(EntityIds, [](const int32, FPerfCompactTransformComponent& Component)
		{
			Component.Transform = FInterpolatedTransform(FTransform::Identity);
		});
		Pipeline.EndTick();
		Pipeline.RenderExact();
		Pipeline.GarbageCollect();

		TArray<FPerfEntityId> MovingIds;
		for (const int32 Row : MovingRows)
		{
			MovingIds.Add(EntityIds[Row]);
		}
		FPhaseSamples OpenSamples, WriteSamples, CloseSamples, RenderSamples, CollectSamples, FrameSamples;
		for (int32 FrameIndex = 0; FrameIndex < 4 * GWarmupFrames + GMeasuredFrames; ++FrameIndex)
		{
			const double Open = Pipeline.BeginTick();
			const double Write = FPerfPipeline::Time([&Pipeline, &MovingIds, FrameIndex]
			{
				Pipeline.StateStream.OverwriteComponentBatch<FPerfCompactTransformComponent>(MovingIds, [FrameIndex](const int32 IdIndex, FPerfCompactTransformComponent& Component)
				{
					Component.Transform = FInterpolatedTransform(FTransform(FVector(double(IdIndex), double(FrameIndex), 0.0)));
				});
			});
			const double Close = Pipeline.EndTick();
			const double Render = Pipeline.RenderMid();
			const double Collect = Pipeline.GarbageCollect();
			if (FrameIndex >= 4 * GWarmupFrames)
			{
				OpenSamples.Add(Open);
				WriteSamples.Add(Write);
				CloseSamples.Add(Close);
				RenderSamples.Add(Render);
				CollectSamples.Add(Collect);
				FrameSamples.Add(Open + Write + Close + Render + Collect);
			}
		}

		char Config[64];
		snprintf(Config, sizeof(Config), "%5d moving, %s", NumMoving, Layout == EMoverLayout::Scattered ? "scattered" : (Layout == EMoverLayout::OneRun ? "one run" : "dynamic"));
		OpenSamples.PrintRow("FewMoving", Config, "open (retire)");
		WriteSamples.PrintRow("FewMoving", Config, "writes");
		CloseSamples.PrintRow("FewMoving", Config, "close");
		RenderSamples.PrintRow("FewMoving", Config, "consumer frame");
		CollectSamples.PrintRow("FewMoving", Config, "consumer GC");
		FrameSamples.PrintRow("FewMoving", Config, "whole frame");
		const FStreamMemoryStats ProducerStats = Pipeline.Game().GetMemoryStats();
		const FStreamMemoryStats ConsumerStats = Pipeline.Render().GetMemoryStats();
		printf("  %-22s | %-38s | MB: value blocks %.1f (one copy %.1f) | producer bookkeeping %.1f | consumer %.1f\n",
			"FewMoving", Config, ToMB(ProducerStats.ValueBytes), double(NumEntities) * sizeof(FPerfCompactTransformComponent) / (1024.0 * 1024.0),
			ToMB(ProducerStats.GetBookkeepingBytes()), ToMB(ConsumerStats.GetBookkeepingBytes()));

		Pipeline.BeginTick();
		Pipeline.StateStream.ReleaseEntityBatch(TArrayView<FPerfEntityId>(EntityIds));
		Pipeline.EndTick();
		Pipeline.Exit();
	}
}

TEST_CASE("StateStreamPerf::FewMoving", "[StateStream][Perf][.]")
{
	printf("\n-- FewMoving: 1M transforms spawned, then a few moving every tick; one consumer blending mid-frame --\n");
	for (const int32 NumMoving : {0, 200, 2000})
	{
		for (const EMoverLayout Layout : {EMoverLayout::Scattered, EMoverLayout::OneRun, EMoverLayout::Dynamic})
		{
			RunFewMovingCase(NumMoving, Layout);
		}
	}
}

namespace
{
	////////////////////////////////////////////////////////////////////////////////////////////////////
	// Spikes
	////////////////////////////////////////////////////////////////////////////////////////////////////

	/** Samples of the one-off phases of a run, kept in the order the run takes them, one sample per run */
	struct FSpikeSamples
	{
		TArray<TPair<FString, FPhaseSamples>> Phases;
		int32 Next = 0;

		void Add(const TCHAR* Phase, const double Seconds)
		{
			if (Next == Phases.Num())
			{
				Phases.Emplace(Phase, FPhaseSamples());
			}
			check(Phases[Next].Key == Phase);
			Phases[Next++].Value.Add(Seconds);
		}

		void Print(const char* Config)
		{
			for (TPair<FString, FPhaseSamples>& Phase : Phases)
			{
				Phase.Value.PrintRow("Spikes", Config, TCHAR_TO_ANSI(*Phase.Key));
			}
		}
	};

	/** 1M 56-byte transforms spawned in one tick, then a share of them modified every tick (the first writes after the spawn,
	 *  and the spawn tick retiring), then all of them released in one tick and spawned again into the recycled indices */
	void RunSpikesRun(const int32 WrittenPercent, FSpikeSamples& Samples, TArray<double>& MemoryMB)
	{
		constexpr int32 NumEntities = 1000000;
		FPerfPipeline Pipeline;
		TArray<FPerfEntityId> EntityIds;
		EntityIds.SetNum(NumEntities);
		TArray<FPerfEntityId> WrittenIds;
		const auto ValuesMB = [&Pipeline]
		{
			return double(Pipeline.Game().template GetComponentArray<FPerfCompactTransformComponent>()->GetMemorySize()) / (1024.0 * 1024.0);
		};
		const auto BookkeepingMB = [&Pipeline]
		{
			return double(Pipeline.GetMemoryStats().GetBookkeepingBytes()) / (1024.0 * 1024.0);
		};
		int32 MemoryIndex = 0;
		const auto AddMemory = [&MemoryMB, &MemoryIndex](const double MB)
		{
			if (MemoryIndex == MemoryMB.Num())
			{
				MemoryMB.Add(0.0);
			}
			MemoryMB[MemoryIndex] = FMath::Max(MemoryMB[MemoryIndex], MB);
			++MemoryIndex;
		};

		const auto Spawn = [&](const TCHAR* Event)
		{
			Samples.Add(*FString::Printf(TEXT("%s open"), Event), Pipeline.BeginTick());
			Samples.Add(*FString::Printf(TEXT("%s mint"), Event), FPerfPipeline::Time([&]
			{
				Pipeline.StateStream.AddEntityBatch(TArrayView<FPerfEntityId>(EntityIds), [](const int32) { return FPerfEntity(); });
			}));
			Samples.Add(*FString::Printf(TEXT("%s write"), Event), FPerfPipeline::Time([&]
			{
				// A value made once and placed per entity: the stream's cost, not the transform's conversion
				const FInterpolatedTransform SpawnTransform(FTransform::Identity);
				Pipeline.StateStream.OverwriteComponentBatch<FPerfCompactTransformComponent>(EntityIds, [&SpawnTransform](const int32 IdIndex, FPerfCompactTransformComponent& Component)
				{
					Component.Transform = SpawnTransform;
					Component.Transform.Translation.X = double(IdIndex);
				});
			}));
			Samples.Add(*FString::Printf(TEXT("%s close"), Event), Pipeline.EndTick());
			Samples.Add(*FString::Printf(TEXT("%s consumer"), Event), Pipeline.RenderExact());
			Samples.Add(*FString::Printf(TEXT("%s consumer GC"), Event), Pipeline.GarbageCollect());
		};
		const auto WriteTicks = [&](const TCHAR* Event, const int32 NumTicks)
		{
			WrittenIds.Reset();
			for (int32 IdIndex = 0; WrittenPercent > 0 && IdIndex < NumEntities; IdIndex += 100 / WrittenPercent)
			{
				WrittenIds.Add(EntityIds[IdIndex]);
			}
			for (int32 Tick = 1; Tick <= NumTicks; ++Tick)
			{
				Samples.Add(*FString::Printf(TEXT("%s %d open"), Event, Tick), Pipeline.BeginTick());
				const int32 Frame = Pipeline.Frame;
				Samples.Add(*FString::Printf(TEXT("%s %d write"), Event, Tick), FPerfPipeline::Time([&]
				{
					Pipeline.StateStream.ModifyComponentBatch<FPerfCompactTransformComponent>(WrittenIds, [Frame](const int32, FPerfCompactTransformComponent& Component)
					{
						Component.Transform.Translation.Y = double(Frame);
					});
				}));
				Samples.Add(*FString::Printf(TEXT("%s %d close"), Event, Tick), Pipeline.EndTick());
				Samples.Add(*FString::Printf(TEXT("%s %d mid-frame"), Event, Tick), Pipeline.RenderMid());
				Samples.Add(*FString::Printf(TEXT("%s %d consumer GC"), Event, Tick), Pipeline.GarbageCollect());
			}
		};

		Spawn(TEXT("spawn"));
		AddMemory(ValuesMB());
		AddMemory(BookkeepingMB());
		WriteTicks(TEXT("tick"), 4);
		AddMemory(ValuesMB());
		AddMemory(BookkeepingMB());

		Samples.Add(TEXT("despawn open"), Pipeline.BeginTick());
		Samples.Add(TEXT("despawn release"), FPerfPipeline::Time([&]
		{
			Pipeline.StateStream.ReleaseEntityBatch(TArrayView<FPerfEntityId>(EntityIds));
		}));
		Samples.Add(TEXT("despawn close"), Pipeline.EndTick());
		Samples.Add(TEXT("despawn consumer"), Pipeline.RenderExact());
		Samples.Add(TEXT("despawn consumer GC"), Pipeline.GarbageCollect());
		for (int32 Tick = 1; Tick <= 3; ++Tick)
		{
			Samples.Add(*FString::Printf(TEXT("empty %d open"), Tick), Pipeline.BeginTick());
			Pipeline.EndTick();
			Samples.Add(*FString::Printf(TEXT("empty %d consumer"), Tick), Pipeline.RenderExact());
			Samples.Add(*FString::Printf(TEXT("empty %d consumer GC"), Tick), Pipeline.GarbageCollect());
		}
		// Past the blocks' trim window: the ones nobody needs went back to the system
		for (int32 Tick = 4; Tick <= 20; ++Tick)
		{
			Pipeline.BeginTick();
			Pipeline.EndTick();
			Pipeline.RenderExact();
			Pipeline.GarbageCollect();
		}
		AddMemory(ValuesMB());
		AddMemory(BookkeepingMB());

		Spawn(TEXT("respawn"));
		WriteTicks(TEXT("respawn tick"), 6);
		AddMemory(ValuesMB());
		AddMemory(BookkeepingMB());

		Pipeline.BeginTick();
		Pipeline.StateStream.ReleaseEntityBatch(TArrayView<FPerfEntityId>(EntityIds));
		Pipeline.EndTick();
		Pipeline.Exit();
	}
}

TEST_CASE("StateStreamPerf::Spikes", "[StateStream][Perf][.]")
{
	printf("\n-- Spikes: 1M 56-byte transforms spawned in one tick, then part modified each tick, all released in one tick, spawned again; 5 runs --\n");
	for (const int32 WrittenPercent : {100, 1})
	{
		FSpikeSamples Samples;
		TArray<double> MemoryMB;
		for (int32 Run = 0; Run < 5; ++Run)
		{
			Samples.Next = 0;
			RunSpikesRun(WrittenPercent, Samples, MemoryMB);
		}
		char Config[64];
		snprintf(Config, sizeof(Config), "%3d%% modified per tick", WrittenPercent);
		Samples.Print(Config);
		printf("  %-22s | %-38s | MB values / bookkeeping: after spawn %.1f / %.1f, after 4 ticks %.1f / %.1f, 20 ticks after despawn %.1f / %.1f, after respawn and 6 ticks %.1f / %.1f\n",
			"Spikes", Config, MemoryMB[0], MemoryMB[1], MemoryMB[2], MemoryMB[3], MemoryMB[4], MemoryMB[5], MemoryMB[6], MemoryMB[7]);
	}
}

// A stream where nothing happens, like the lights of a level: a few entities written once, then empty ticks. Every phase
// should cost next to nothing. With the stat shown, its own work (the producer's snapshot, the consumers' memory) adds in.
TEST_CASE("StateStreamPerf::IdleStream", "[StateStream][Perf][.]")
{
	printf("\n-- IdleStream: 12 entities, 3 components written once, then 3 empty ticks and a consumer frame per game frame --\n");
	// With workers, as in game: a parallel replay of the components would wake them every frame
	const bool bStartedTaskGraph = !FTaskGraphInterface::IsRunning();
	if (bStartedTaskGraph)
	{
		InitTaskGraph(true /*bMultiThreaded*/);
	}

	// What waking the workers for the 3 components costs, for reference
	{
		FPhaseSamples DispatchSamples;
		for (int32 FrameIndex = 0; FrameIndex < 200; ++FrameIndex)
		{
			DispatchSamples.Add(FPerfPipeline::Time([] { ParallelFor(3, [](const int32 Index) {}); }));
			FPlatformProcess::Sleep(0.001f);
		}
		DispatchSamples.PrintRow("IdleStream", "reference", "empty ParallelFor(3)");
	}

	for (const bool bStatShown : {false, true})
	{
		FPerfPipeline Pipeline;
		TArray<FPerfHandle> Handles;
		Pipeline.BeginTick();
		for (int32 EntityIndex = 0; EntityIndex < 12; ++EntityIndex)
		{
			FPerfHandle& Handle = Handles.Add_GetRef(Pipeline.Game().AddEntityData(FPerfEntity()));
			Handle.SetComponentData(FSmall0());
			Handle.SetComponentData(FSmall1());
			Handle.SetComponentData(FSmall2());
		}
		Pipeline.EndTick();
		Pipeline.RenderExact();
		Pipeline.GarbageCollect();

		class FNullDebugRenderer : public IStateStreamDebugRenderer
		{
		public:
			virtual void DrawText(const FStringView& Text, const FColor& Color) override {}
		};
		FNullDebugRenderer NullRenderer;
		FPhaseSamples OpenSamples, CloseSamples, InterpolateSamples, SystemsSamples, CollectSamples;
		constexpr int32 NumFrames = 200;
		for (int32 FrameIndex = 0; FrameIndex < NumFrames; ++FrameIndex)
		{
			if (bStatShown)
			{
				IStateStreamDebugRenderer::GetDebugTimings().MarkActive();
				Pipeline.Game().RenderDebugData(NullRenderer);
			}
			double OpenSeconds = 0.0;
			double CloseSeconds = 0.0;
			for (int32 TickIndex = 0; TickIndex < 3; ++TickIndex)
			{
				OpenSeconds += Pipeline.BeginTick();
				CloseSeconds += Pipeline.EndTick();
			}
			const double InterpolateSeconds = Pipeline.RenderMid();
			const double SystemsSeconds = FPerfPipeline::Time([&Pipeline] { Pipeline.Consumer->ExecuteRegisteredSystems(); });
			const double CollectSeconds = Pipeline.GarbageCollect();
			OpenSamples.Add(OpenSeconds);
			CloseSamples.Add(CloseSeconds);
			InterpolateSamples.Add(InterpolateSeconds);
			SystemsSamples.Add(SystemsSeconds);
			CollectSamples.Add(CollectSeconds);
		}
		const char* Config = bStatShown ? "stat shown" : "stat hidden";
		OpenSamples.PrintRow("IdleStream", Config, "3 opens");
		CloseSamples.PrintRow("IdleStream", Config, "3 closes");
		InterpolateSamples.PrintRow("IdleStream", Config, "interpolate");
		SystemsSamples.PrintRow("IdleStream", Config, "systems");
		CollectSamples.PrintRow("IdleStream", Config, "consumer GC");
		const FStreamMemoryStats ProducerMemory = Pipeline.Game().GetMemoryStats();
		const FStreamMemoryStats ConsumerMemory = Pipeline.Render().GetMemoryStats();
		printf("  IdleStream             | %-38s | producer memory  | entities %llu B | components %llu B (values %llu B) | overhead %llu B\n", Config,
			ProducerMemory.EntityBytes, ProducerMemory.ComponentBytes, ProducerMemory.ValueBytes, ProducerMemory.OverheadBytes);
		printf("  IdleStream             | %-38s | consumer memory  | entities %llu B | components %llu B | overhead %llu B\n", Config,
			ConsumerMemory.EntityBytes, ConsumerMemory.ComponentBytes, ConsumerMemory.OverheadBytes);

		Pipeline.BeginTick();
		for (FPerfHandle& Handle : Handles)
		{
			Handle.ReleaseEntityData();
		}
		Pipeline.EndTick();
		Pipeline.Exit();
	}

	if (bStartedTaskGraph)
	{
		CleanupTaskGraph();
	}
}
