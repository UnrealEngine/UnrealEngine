// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/Adapters/CacheAdapter.h"
#include "ChaosDeformableBase/DeformableCacheFrame.h"
#include "HAL/CriticalSection.h"

#if USE_USD_SDK && DO_USD_CACHING
#include "UsdWrappers/UsdStage.h"
#endif // USE_USD_SDK && DO_USD_CACHING

class UChaosCache;
class UDeformableComponent;
struct FObservedComponent;

namespace UE::Chaos::Deformable
{
	class FDeformableSimulationProxy;

	// Bridges UDeformableComponent into the Chaos Cache framework, delegating per-frame serialization to Chaos::FDeformableCacheSchema.
	class FDeformableComponentCacheAdapter : public ::Chaos::FComponentCacheAdapter
	{
	public:
		virtual ~FDeformableComponentCacheAdapter();

		// ~Begin FComponentCacheAdapter interface
		virtual SupportType            SupportsComponentClass(UClass* InComponentClass) const override;
		virtual UClass*                GetDesiredClass() const override;
		virtual uint8                  GetPriority() const override;
		virtual FGuid                  GetGuid() const override;
		virtual bool                   ValidForPlayback(UPrimitiveComponent* InComponent, UChaosCache* InCache) const override;
		virtual ::Chaos::FPhysicsSolver* GetComponentSolver(UPrimitiveComponent* InComponent) const override;
		virtual ::Chaos::FPhysicsSolverEvents* BuildEventsSolver(UPrimitiveComponent* InComponent) const override;
		virtual void                   SetRestState(UPrimitiveComponent* InComponent, UChaosCache* InCache, const FTransform& InRootTransform, ::Chaos::FReal InTime) const override;
		virtual bool                   InitializeForRecord(UPrimitiveComponent* InComponent, FObservedComponent& InObserved) override;
		virtual bool                   InitializeForPlayback(UPrimitiveComponent* InComponent, FObservedComponent& InObserved, float InTime) override;
		virtual void                   InitializeForLoad(UPrimitiveComponent* InComponent, FObservedComponent& InObserved) override;
		virtual void                   Record_PostSolve(UPrimitiveComponent* InComp, const FTransform& InRootTransform, FPendingFrameWrite& OutFrame, ::Chaos::FReal InTime) const override;
		virtual void                   Playback_PreSolve(UPrimitiveComponent*								InComponent,
														 UChaosCache*										InCache,
														 ::Chaos::FReal										InTime,
														 FPlaybackTickRecord&								TickRecord,
														 TArray<::Chaos::TPBDRigidParticleHandle<::Chaos::FReal, 3>*>& OutUpdatedRigids) const override;
		virtual void                   WaitForSolverTasks(UPrimitiveComponent* InComponent) const override;
		virtual void                   Finalize() override;
#if USE_USD_SDK && DO_USD_CACHING
		virtual void                   FinalizeComponent(UPrimitiveComponent* InComponent, UChaosCache* InCache) override;
#endif // USE_USD_SDK && DO_USD_CACHING
		virtual bool                   SupportsRestartSimulation() const override { return true; }
		virtual bool                   SupportsPlayWhileRecording() const override { return true; }
		virtual bool                   ShouldStopRecording() const override { return bRecordingShouldStop; }
		// ~End FComponentCacheAdapter interface

	private:
		UDeformableComponent* GetDeformableComponent(UPrimitiveComponent* InComponent) const;
		FDeformableSimulationProxy* GetProxy(UPrimitiveComponent* InComponent) const;

		// Set during recording when a non-finite (exploded) frame is produced and bStopCacheOnNonFinite is set.
		mutable bool bRecordingShouldStop = false;

#if USE_USD_SDK && DO_USD_CACHING
		// Forward declaration for PublishUSDRecordedRange's signature (defined below).
		struct FPrimitiveStage;

		// Reads the cached USD points and muscle activations at TargetTime, and the reference transforms from InCache, into a cache frame for the proxy. Returns false when nothing was read.
		bool ReadUSDCacheFrame(UPrimitiveComponent* InComponent, UChaosCache* InCache, ::Chaos::FReal TargetTime, UE::Chaos::Deformable::FDeformableCacheFrame& OutCacheFrame, TArray<float>& OutParticleActivations) const;

		// Seeds cached positions and velocities at RestartTime so a resumed recording continues with the real post-solve V.
		void LoadStateForRestartUSD(UPrimitiveComponent* InComponent, ::Chaos::FReal RestartTime) const;

		// Publishes the USD stage's recorded extent (frame count + duration) onto the cache; assumes CacheUSDStageCS is held.
		void PublishUSDRecordedRange(UChaosCache* InCache, const FPrimitiveStage& PrimitiveStage) const;

		bool bReadOnly = false;
		bool bUseMonolith = true; // move to cvarparams when value clips is an option

		// Per-primitive USD stage data; mirrors FFleshCacheAdapter::FPrimitiveStage.
		struct FPrimitiveStage
		{
			FString FilePath;
			FString PrimPath;
			double MinTime = TNumericLimits<double>::Max();
			double MaxTime = TNumericLimits<double>::Lowest();
			UE::FUsdStage MonolithStage;
		};
		mutable TMap<UPrimitiveComponent*, FPrimitiveStage> PrimitiveStages;

		// Serializes USD stage writes (recording worker thread) against reads (game-thread scrub) so finished frames stay viewable mid-bake.
		mutable FCriticalSection CacheUSDStageCS;
#endif // USE_USD_SDK && DO_USD_CACHING
	};
}
