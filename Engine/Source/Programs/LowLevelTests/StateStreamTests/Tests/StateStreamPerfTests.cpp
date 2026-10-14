// Copyright Epic Games, Inc. All Rights Reserved.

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
#include "StateStreamTestLane.h"
#include "Async/ParallelFor.h"
#include "Async/TaskGraphInterfaces.h"
#include "Containers/Queue.h"
#include "HAL/PlatformTime.h"
#include "HAL/PlatformMemory.h"
#include "HAL/Thread.h"
#include "Math/VectorRegister.h"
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

		Private::TProducerProxy<FPerfEntity>& Game() { return GetProducerProxy(StateStream); }
		Private::TConsumerProxy<FPerfEntity>& Render() { return GetConsumerProxy(StateStream); }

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

		const uint64 TopologyBytes = Pipeline.Game().GetProducerTick<EComponentTickType::Newest>()->EntityAccessor.GetTopologySize();
		const uint32 NumRetainedTicks = Pipeline.Game().NumProducerTicks();
		const int32 NumPooledTicks = Pipeline.Game().NumPooledTicks();

		char Config[64];
		snprintf(Config, sizeof(Config), "%d ent, %d%% dirty, %d seal, %d cons", NumEntities, DirtyPercent, NumSeals, NumConsumers);
		ProducerSamples.PrintRow("ScaleAndSeals", Config, "Producer frame");
		ConsumerSamples.PrintRow("ScaleAndSeals", Config, "BeginConsumerFrame");
		GarbageCollectSamples.PrintRow("ScaleAndSeals", Config, "EndConsumerFrame");
		printf("  %-22s | %-38s | topology %7.1f MB/tick, copied %7.1f MB/frame, held %7.1f MB (%u retained + %d pooled + %d consumers) | memory +%8.1f MB\n",
			"ScaleAndSeals", Config, ToMB(TopologyBytes), ToMB(TopologyBytes * NumSeals),
			ToMB(TopologyBytes * (NumRetainedTicks + NumPooledTicks + NumConsumers)), NumRetainedTicks, NumPooledTicks, NumConsumers,
			UsedPhysicalMB() - StartMB);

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
		uint64 PeakTopologyBytes = 0;
		uint32 PeakRetainedTicks = 0;
		int32 FuseFrame = INDEX_NONE;
		int32 NumFastBlockedFrames = 0;
		int32 RecoveryFrames = INDEX_NONE;
		uint32 LastFastTickIndex = 0;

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

			// Exact-time frames: a fused lane clamps them to its newest published tick
			FastConsumer.BeginConsumerFrame(Pipeline.TickTime());
			if (!bIsStalled)
			{
				StalledConsumer.BeginConsumerFrame(Pipeline.TickTime());
			}

			const uint32 FastTickIndex = Pipeline.Render().GetConsumerTick<EComponentTickType::Interpolated>()->TickIndex;
			const bool bFastAdvanced = FastTickIndex != LastFastTickIndex;
			LastFastTickIndex = FastTickIndex;

			FastConsumer.EndConsumerFrame();
			if (!bIsStalled)
			{
				StalledConsumer.EndConsumerFrame();
			}

			if (bIsStalled && !bFastAdvanced)
			{
				++NumFastBlockedFrames;
				if (FuseFrame == INDEX_NONE)
				{
					FuseFrame = FrameIndex - StallStart;
				}
			}
			if (FrameIndex >= StallEnd && RecoveryFrames == INDEX_NONE && bFastAdvanced)
			{
				RecoveryFrames = FrameIndex - StallEnd;
			}

			const uint32 NumRetainedTicks = Pipeline.Game().NumProducerTicks();
			const uint64 TopologyBytes = Pipeline.Game().GetProducerTick<EComponentTickType::Newest>()->EntityAccessor.GetTopologySize();
			PeakRetainedTicks = FMath::Max(PeakRetainedTicks, NumRetainedTicks);
			PeakTopologyBytes = FMath::Max(PeakTopologyBytes, TopologyBytes * NumRetainedTicks);
			PeakMB = FMath::Max(PeakMB, UsedPhysicalMB());
		}

		char Config[64];
		snprintf(Config, sizeof(Config), "%d ent, %d%% dirty, %d seal, stall %d", NumEntities, DirtyPercent, NumSeals, StallFrames);
		printf("  %-22s | %-38s | fused after %d stalled frames, fast consumer blocked %d frames, recovered after %d frames\n",
			"StalledConsumer", Config, FuseFrame, NumFastBlockedFrames, RecoveryFrames);
		printf("  %-22s | %-38s | peak %u retained ticks, %7.1f MB topology | memory peak +%8.1f MB, end +%8.1f MB, retained after resume %u\n",
			"StalledConsumer", Config, PeakRetainedTicks, ToMB(PeakTopologyBytes), PeakMB - StartMB, UsedPhysicalMB() - StartMB,
			Pipeline.Game().NumProducerTicks());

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

TEST_CASE("StateStream::ParallelBoneInterpolation", "[StateStream]")
{
	// End-to-end correctness of the shipped design at production scale, through the REAL stream API:
	// 1000 entities x 128 FMatrix44f bones, linear-lerp component, with the task graph running so
	// InterpolateConsumerData takes its ParallelFor branch (1000 dirty > the 256 threshold). Every one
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
			Handles[EntityIndex].OverwriteComponentData<FPerfBonesLinearComponent>().Bones = MakeBones(EntityIndex, 100.0f).Bones;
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
	// lock-free boundary at once: RT retirement watermark vs GT tick reclaim (OldestRetainedTickIndex), GT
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

				Private::TConsumerProxy<FPerfEntity>& Render = GetConsumerProxy(StateStream);
				Render.QueryFilteredEntities(Filter::Valid<FPerfBonesLinearComponent>,
					[&Render, Tick, bExactTick, &BadValues, &TornReads, &BadPrints, &EntitiesVerified](const FPerfEntity&, const int32 EntityIndex, const TComponentIterator<FPerfEntity>&)
					{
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
						const bool bDeletedThisWindow = Render.HasDeletedEntity(EntityIndex);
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
								Render.HasDeletedEntity(EntityIndex) ? 1 : 0,
								Render.HasCreatedEntity(EntityIndex) ? 1 : 0,
								Render.HasDirtyEntity(EntityIndex) ? 1 : 0);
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
				FPerfBonesLinearComponent& Component = Handles[HandleIndex].OverwriteComponentData<FPerfBonesLinearComponent>();
				const int32 EntityIndex = int32(Handles[HandleIndex].GetEntityIndex());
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
	printf("   Decision input: dirty=0%% isolates pure per-tick copy-forward (CoW tick sharing worth it?)\n");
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
	printf("   Decision input: dirty=0%% rows are pure copy-forward cost, seals=4 the per-seal tax, held MB the per-tick snapshot footprint\n");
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
					Handles[MeshIndex].OverwriteComponentData<FPerfBonesLinearComponent>().Bones = ComposeScratch;
				}
				break;
			case EPublishMode::Swap:
				// Swap-publish: compose into the pooled payload, SWAP buffers with the slot; the
				// producer gets the slot's previous buffer back as next frame's scratch. Zero
				// allocation, zero transfer memcpy, and the producer never writes stream memory.
				for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
				{
					ComposePoseInto(ComposeScratch, float(WriteCounter));
					Swap(Handles[MeshIndex].OverwriteComponentData<FPerfBonesLinearComponent>().Bones, ComposeScratch);
				}
				break;
			case EPublishMode::Compose:
				// I2 end state (zero-copy publish): the producer composes straight into the stream
				// slot, so the compose write IS the publish.
				for (int32 MeshIndex = 0; MeshIndex < NumMeshes; ++MeshIndex)
				{
					ComposePoseInto(Handles[MeshIndex].OverwriteComponentData<FPerfBonesLinearComponent>().Bones, float(WriteCounter));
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
		const auto CountVisit = [&FrameVisited](const FPerfEntity&, const int32, const TComponentIterator<FPerfEntity>&) { ++FrameVisited; };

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
