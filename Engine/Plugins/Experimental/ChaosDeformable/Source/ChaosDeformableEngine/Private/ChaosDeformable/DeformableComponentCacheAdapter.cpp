// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/DeformableComponentCacheAdapter.h"

#if USE_USD_SDK && DO_USD_CACHING
#include "Chaos/Range.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "ChaosCachingUSD/CacheAdapterHelpers.h"
#include "ChaosCachingUSD/Operations.h"
#include "USDConversionUtils.h" // for UsdUtils::GetPrimPathForObject()
#include "USDMemory.h"
#include "USDIncludesStart.h"
	#include "pxr/base/gf/vec3f.h"
	#include "pxr/base/vt/array.h"
#include "USDIncludesEnd.h"
#endif // USE_USD_SDK && DO_USD_CACHING

#include "HAL/IConsoleManager.h"
#include "Chaos/CacheManagerActor.h"
#include "Chaos/ChaosCache.h"
#include "ChaosDeformable/DeformableCacheSchema.h"
#include "ChaosDeformable/DeformableComponent.h"
#include "ChaosDeformable/DeformableSimulationProxy.h"
#include "ChaosDeformable/DeformableUSDCachePaths.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableFleshConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSoftBodyConstraints.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"
#include "Chaos/Deformable/GaussSeidelMainConstraint.h"

#if USE_USD_SDK && DO_USD_CACHING
DEFINE_LOG_CATEGORY_STATIC(LogChaosDeformableCache, Log, All);
#endif // USE_USD_SDK && DO_USD_CACHING

namespace UE::Chaos::Deformable
{
	// Stop a deformable cache bake when Gauss-Seidel clamps more than this many particles' dx in a recorded frame (an exploding sim); 0 = stop on any clamp.
	static int32 GMaxGSDxFailuresBeforeStop = 0;
	static FAutoConsoleVariableRef CVarMaxGSDxFailuresBeforeStop(
		TEXT("p.Chaos.DeformableCaching.MaxGSDxFailuresBeforeStop"),
		GMaxGSDxFailuresBeforeStop,
		TEXT("Stop a deformable cache bake when the Gauss-Seidel solver clamps more than this many particles' dx in a recorded frame. 0 = stop on any clamp. [def: 0]"));

	// Total particles whose dx the Gauss-Seidel solver clamped (too large) across all soft bodies in the last step.
	static int32 CountGSDxFailures(::Chaos::Softs::FUnifiedDeformableSolver& Solver)
	{
		int32 Total = 0;
		for (const ::Chaos::FDeformableSimulationBase* Deformable : Solver.GetDeformables())
		{
			if (!Deformable || Deformable->GetParticleRangeId() == INDEX_NONE)
			{
				continue;
			}
			::Chaos::FDeformableSoftBodyConstraints* const Constraints = Solver.FindSoftBodyDeformableConstraints(Deformable->GetParticleRangeId());
			if (const TSharedPtr<::Chaos::Softs::FGaussSeidelMainConstraints> GSMain = Constraints ? Constraints->GetGSMainConstraint() : nullptr)
			{
				Total += GSMain->GetLastFailureCount();
			}
		}
		return Total;
	}


	FDeformableComponentCacheAdapter::~FDeformableComponentCacheAdapter()
	{
#if USE_USD_SDK && DO_USD_CACHING
		for (TPair<UPrimitiveComponent*, FPrimitiveStage>& PrimitiveStage : PrimitiveStages)
		{
			if (PrimitiveStage.Value.MonolithStage)
			{
				UE::ChaosCachingUSD::CloseStage(PrimitiveStage.Value.MonolithStage);
			}
		}
#endif // USE_USD_SDK && DO_USD_CACHING
	}

	::Chaos::FComponentCacheAdapter::SupportType FDeformableComponentCacheAdapter::SupportsComponentClass(UClass* InComponentClass) const
	{
		const UClass* Desired = GetDesiredClass();
		if (InComponentClass == Desired)
		{
			return ::Chaos::FComponentCacheAdapter::SupportType::Direct;
		}
		else if (InComponentClass->IsChildOf(Desired))
		{
			return ::Chaos::FComponentCacheAdapter::SupportType::Derived;
		}
		return ::Chaos::FComponentCacheAdapter::SupportType::None;
	}

	UClass* FDeformableComponentCacheAdapter::GetDesiredClass() const
	{
		return UDeformableComponent::StaticClass();
	}

	uint8 FDeformableComponentCacheAdapter::GetPriority() const
	{
		return EngineAdapterPriorityBegin;
	}

	FGuid FDeformableComponentCacheAdapter::GetGuid() const
	{
		return FGuid(0xD1F0A5C8, 0xB49B4A38, 0xB79FE2C6, 0x6E1D5B71);
	}

	bool FDeformableComponentCacheAdapter::ValidForPlayback(UPrimitiveComponent* InComponent, UChaosCache* InCache) const
	{
		if (!GetDeformableComponent(InComponent))
		{
			return false;
		}
#if USE_USD_SDK && DO_USD_CACHING
		// USD playback reads from a .usd file rather than the UChaosCache, so the component alone is sufficient.
		return true;
#else
		return ::Chaos::FDeformableCacheSchema::CacheIsValidForPlayback(InCache);
#endif // USE_USD_SDK && DO_USD_CACHING
	}

	::Chaos::FPhysicsSolver* FDeformableComponentCacheAdapter::GetComponentSolver(UPrimitiveComponent* /*InComponent*/) const
	{
		return nullptr;
	}

	::Chaos::FPhysicsSolverEvents* FDeformableComponentCacheAdapter::BuildEventsSolver(UPrimitiveComponent* InComponent) const
	{
		if (FDeformableSimulationProxy* Proxy = GetProxy(InComponent))
		{
			return Proxy->GetSolver();
		}
		return nullptr;
	}

	void FDeformableComponentCacheAdapter::SetRestState(UPrimitiveComponent* InComponent, UChaosCache* InCache, const FTransform& /*InRootTransform*/, ::Chaos::FReal InTime) const
	{
		FDeformableSimulationProxy* Proxy = GetProxy(InComponent);
		if (!Proxy || !Proxy->GetSolver())
		{
			return;
		}

		// Refresh the stashed non-init input buffer so the reference-space transform matches the render's Data.Transform, keeping debug draws of raw solver positions unrotated.
		// The proxy rejects a new input buffer while a step is in flight
		Proxy->CompleteParallelSimulation_GameThread();
		Proxy->RefreshLatestInputBuffer_GameThread(0.f);

#if USE_USD_SDK && DO_USD_CACHING
		FDeformableCacheFrame CacheFrame;
		TArray<float> ParticleActivations;
		if (ReadUSDCacheFrame(InComponent, InCache, InTime, CacheFrame, ParticleActivations))
		{
			Proxy->SetCacheFrame_GameThread(MoveTemp(CacheFrame));  // Completes any running step before writing the solver
			Proxy->ApplyCacheParticleActivations(ParticleActivations);
		}
#else
		// Load X only - V seeding for restart is deferred to InitializeForRecord (where bRestartSimulation is populated).
		if (!InCache)
		{
			return;
		}
		FDeformableCacheFrame CacheFrame;
		::Chaos::FDeformableCacheSchema::LoadCacheFrame(*InCache, InTime, CacheFrame);
		Proxy->SetCacheFrame_GameThread(MoveTemp(CacheFrame));
#endif // USE_USD_SDK && DO_USD_CACHING

		// Write the frame back to the render data even when no simulation task was in flight
		Proxy->PostSimulate_GameThread();
		InComponent->MarkRenderDynamicDataDirty();
#if WITH_EDITOR
		if (UDeformableComponent* DeformableComponent = GetDeformableComponent(InComponent))
		{
			DeformableComponent->SetTickOnceInEditor();
		}
#endif
	}

	bool FDeformableComponentCacheAdapter::InitializeForRecord(UPrimitiveComponent* InComponent, FObservedComponent& InObserved)
	{
		FDeformableSimulationProxy* Proxy = GetProxy(InComponent);
		if (!Proxy || !Proxy->GetSolver())
		{
			return false;
		}

		// Clear any explosion stop left over from a prior recording session.
		bRecordingShouldStop = false;

#if USE_USD_SDK && DO_USD_CACHING
		UDeformableComponent* const DeformableComponent = GetDeformableComponent(InComponent);
		if (!DeformableComponent)
		{
			return false;
		}

		const FString CacheDir = GetUSDCacheDirectory(InObserved);
		IPlatformFile& PlatformFile = FPlatformFileManager::Get().GetPlatformFile();
		if (!PlatformFile.DirectoryExists(*CacheDir) && !PlatformFile.CreateDirectoryTree(*CacheDir))
		{
			UE_LOGF(LogChaosDeformableCache, Error, "Failed to create output directory: '%ls'", *CacheDir);
			return false;
		}

		const FString CompName = GetUSDCacheFileName(DeformableComponent);
		FPrimitiveStage& PrimitiveStage = PrimitiveStages.FindOrAdd(InComponent);
		PrimitiveStage.PrimPath = UsdUtils::GetPrimPathForObject(DeformableComponent);

		if (bUseMonolith)
		{
			bReadOnly = false;
			const FString Ext = UE::ChaosCachingUSD::GetCacheWriteBinaryUSD() ? FString(TEXT("usd")) : FString(TEXT("usda"));
			PrimitiveStage.FilePath = FPaths::Combine(CacheDir, FString::Printf(TEXT("%s.%s"), *CompName, *Ext));

			if (UE::ChaosCachingUSD::GetCacheNoClobberUSD() && PlatformFile.FileExists(*PrimitiveStage.FilePath))
			{
				// Rename 'path/to/file.usd' to 'path/to/file_#.usd' rather than overwriting.
				FString UniqueFilePath;
				int32 Version = 1;
				do
				{
					UniqueFilePath = FPaths::Combine(CacheDir, FString::Printf(TEXT("%s_%d.%s"), *CompName, Version++, *Ext));
				} while (PlatformFile.FileExists(*UniqueFilePath));

				const bool bMoved = bRestartSimulation ? PlatformFile.CopyFile(*UniqueFilePath, *PrimitiveStage.FilePath) : PlatformFile.MoveFile(*UniqueFilePath, *PrimitiveStage.FilePath);
				if (!bMoved)
				{
					UE_LOGF(LogChaosDeformableCache, Error, "Failed to %ls existing cache file: '%ls'", bRestartSimulation ? TEXT("copy") : TEXT("rename"), *PrimitiveStage.FilePath);
					return false;
				}
			}

			if (PrimitiveStage.MonolithStage)
			{
				UE::ChaosCachingUSD::CloseStage(PrimitiveStage.MonolithStage);
			}

			if (bRestartSimulation)
			{
				// Reopen the existing cache and clear the time range that is about to be re-recorded.
				if (!UE::ChaosCachingUSD::OpenStage(PrimitiveStage.FilePath, PrimitiveStage.MonolithStage) ||
					!UE::ChaosCachingUSD::DeletePointsInTimeRange(PrimitiveStage.MonolithStage, PrimitiveStage.PrimPath, RestartTimeStart, RestartTimeEnd))
				{
					UE_LOGF(LogChaosDeformableCache, Error, "Failed to prepare restart USD file: '%ls'", *PrimitiveStage.FilePath);
					return false;
				}
			}
			else if (!UE::ChaosCachingUSD::NewStage(PrimitiveStage.FilePath, PrimitiveStage.MonolithStage))
			{
				UE_LOGF(LogChaosDeformableCache, Error, "Failed to create new USD file: '%ls'", *PrimitiveStage.FilePath);
				return false;
			}
		}
#else
		// Seed finite-difference V into solver particles so the resumed sim continues with the cached velocity instead of V=0.
		if (bRestartSimulation && InObserved.GetChaosCache())
		{
			const ::Chaos::Softs::FSolverReal LastSolverDt = Proxy->GetSolver()->GetDeltaTime();
			const float Dt = LastSolverDt > UE_SMALL_NUMBER ? LastSolverDt : Proxy->GetMaxDeltaTime();
			const ::Chaos::FReal CurrentTime = ::Chaos::FReal(RestartTimeStart);
			const ::Chaos::FReal PreviousTime = FMath::Max(::Chaos::FReal(0.), CurrentTime - ::Chaos::FReal(Dt));
			::Chaos::FDeformableCacheSchema::LoadStateForRestart(*InObserved.GetChaosCache(), CurrentTime, PreviousTime, Dt, *Proxy->GetSolver());
		}
#endif // USE_USD_SDK && DO_USD_CACHING

		// Re-enable the solver in case a prior playback session disabled it.
		Proxy->GameThreadAccess().SetEnableSolver(true);

		// Re-activate any soft bodies a prior playback/scrub session deactivated, so the recorder sees live state.
		::Chaos::Softs::FUnifiedDeformableSolver& Solver = *Proxy->GetSolver();
		for (const ::Chaos::FDeformableSimulationBase* Deformable : Solver.GetDeformables())
		{
			if (Deformable && Deformable->GetParticleRangeId() != INDEX_NONE)
			{
				Solver.EnableParticles(Deformable->GetParticleRangeId(), true);
			}
		}

#if USE_USD_SDK && DO_USD_CACHING
		// Seed the cached state at the restart time so the resumed sim continues with the real post-solve V instead of V=0.
		if (bRestartSimulation)
		{
			LoadStateForRestartUSD(InComponent, ::Chaos::FReal(RestartTimeStart));
		}
#endif // USE_USD_SDK && DO_USD_CACHING

		return true;
	}

	bool FDeformableComponentCacheAdapter::InitializeForPlayback(UPrimitiveComponent* InComponent, FObservedComponent& InObserved, float /*InTime*/)
	{
		FDeformableSimulationProxy* Proxy = GetProxy(InComponent);
		if (!Proxy || !Proxy->GetSolver())
		{
			return false;
		}

#if USE_USD_SDK && DO_USD_CACHING
		UDeformableComponent* const DeformableComponent = GetDeformableComponent(InComponent);
		if (!DeformableComponent)
		{
			return false;
		}

		bReadOnly = true;
		FPrimitiveStage& PrimitiveStage = PrimitiveStages.FindOrAdd(InComponent);
		PrimitiveStage.PrimPath = UsdUtils::GetPrimPathForObject(DeformableComponent);
		PrimitiveStage.FilePath = GetUSDCacheFilePathRO(InObserved, DeformableComponent);

		if (PrimitiveStage.MonolithStage)
		{
			UE::ChaosCachingUSD::CloseStage(PrimitiveStage.MonolithStage);
		}
		if (!UE::ChaosCachingUSD::OpenStage(PrimitiveStage.FilePath, PrimitiveStage.MonolithStage))
		{
			UE_LOGF(LogChaosDeformableCache, Error, "Failed to open USD cache file: '%ls'", *PrimitiveStage.FilePath);
			return false;
		}
#endif // USE_USD_SDK && DO_USD_CACHING

		// Bypass the solver substep entirely while playback drives particle positions.
		Proxy->GameThreadAccess().SetEnableSolver(false);
		return true;
	}

	void FDeformableComponentCacheAdapter::InitializeForLoad(UPrimitiveComponent* InComponent, FObservedComponent& InObserved)
	{
		// Disable the solver during scrub so the refresh tick does not re-drive kinematic particles from the live animation.
		if (FDeformableSimulationProxy* Proxy = GetProxy(InComponent))
		{
			Proxy->GameThreadAccess().SetEnableSolver(false);
		}

#if USE_USD_SDK && DO_USD_CACHING
		UDeformableComponent* const DeformableComponent = GetDeformableComponent(InComponent);
		if (!DeformableComponent)
		{
			return;
		}

		FPrimitiveStage& PrimitiveStage = PrimitiveStages.FindOrAdd(InComponent);
		PrimitiveStage.PrimPath = UsdUtils::GetPrimPathForObject(DeformableComponent);

		// Serialize opening the stage against worker-thread writes during an in-progress bake.
		FScopeLock StageLock(&CacheUSDStageCS);

		// Reuse the already-open stage when scrubbing during an in-progress recording; otherwise open the file read-only.
		if (!PrimitiveStage.MonolithStage)
		{
			PrimitiveStage.FilePath = GetUSDCacheFilePathRO(InObserved, DeformableComponent);
			if (FPlatformFileManager::Get().GetPlatformFile().FileExists(*PrimitiveStage.FilePath))
			{
				UE::ChaosCachingUSD::OpenStage(PrimitiveStage.FilePath, PrimitiveStage.MonolithStage);
				// Publish the cached extent from the USD file so the timeline's recorded-range indicator shows on first open without a re-record.
				PublishUSDRecordedRange(InObserved.GetChaosCache(), PrimitiveStage);
			}
			else
			{
				UE_LOGF(LogChaosDeformableCache, Warning, "USD cache file not found for load: '%ls'", *PrimitiveStage.FilePath);
			}
		}
#endif // USE_USD_SDK && DO_USD_CACHING
	}

	void FDeformableComponentCacheAdapter::Record_PostSolve(UPrimitiveComponent* InComp, const FTransform& /*InRootTransform*/, FPendingFrameWrite& OutFrame, ::Chaos::FReal InTime) const
	{
		FDeformableSimulationProxy* Proxy = GetProxy(InComp);
		if (!Proxy || !Proxy->GetSolver())
		{
			return;
		}

#if USE_USD_SDK && DO_USD_CACHING
		FPrimitiveStage* PrimitiveStage = PrimitiveStages.Find(InComp);
		if (!PrimitiveStage || !PrimitiveStage->MonolithStage)
		{
			return;
		}

		::Chaos::Softs::FUnifiedDeformableSolver& Solver = *Proxy->GetSolver();

		// The reference transforms are light, they go to the Chaos Cache so that playback can re-base the USD particles
		::Chaos::FDeformableCacheSchema::RecordReferenceTransforms(Solver, OutFrame);

		// Gather all particle positions/velocities across deformable ranges in the same global order used on load.
		FScopedUsdAllocs UsdAllocs;
		TArray<::Chaos::TVector<float, 3>> Points, Vels;
		TArray<float> Activations;
		bool bAllFinite = true;
		bool bAnyMuscle = false;
		for (const ::Chaos::FDeformableSimulationBase* Deformable : Solver.GetDeformables())
		{
			if (!Deformable || Deformable->GetParticleRangeId() == INDEX_NONE)
			{
				continue;
			}
			const int32 RangeId = Deformable->GetParticleRangeId();
			const TConstArrayView<::Chaos::Softs::FSolverVec3> Xs = Solver.GetParticleXsView(RangeId);
			const TArrayView<::Chaos::Softs::FSolverVec3> Vs = Solver.GetParticleVsView(RangeId);

			// A flesh soft body with muscles carries per-particle activation; every other body pads with -1 to keep the channel 1-1 with points.
			const ::Chaos::FDeformableFleshConstraints* const Flesh = Solver.GetSoftBodyTypedDeformableConstraints<::Chaos::FDeformableFleshConstraints>(RangeId);
			const TConstArrayView<float> BodyActivation = Flesh ? TConstArrayView<float>(Flesh->GetParticleActivation()) : TConstArrayView<float>();
			const bool bBodyHasActivation = BodyActivation.Num() == Xs.Num();
			bAnyMuscle = bAnyMuscle || bBodyHasActivation;

			Points.Reserve(Points.Num() + Xs.Num());
			Vels.Reserve(Vels.Num() + Xs.Num());
			Activations.Reserve(Activations.Num() + Xs.Num());
			for (int32 LocalIdx = 0; LocalIdx < Xs.Num(); ++LocalIdx)
			{
				const ::Chaos::Softs::FSolverVec3& X = Xs[LocalIdx];
				const ::Chaos::Softs::FSolverVec3 V = Vs.IsValidIndex(LocalIdx) ? Vs[LocalIdx] : ::Chaos::Softs::FSolverVec3::ZeroVector;
				Points.Add(::Chaos::TVector<float, 3>(X.X, X.Y, X.Z));
				Vels.Add(::Chaos::TVector<float, 3>(V.X, V.Y, V.Z));
				Activations.Add(bBodyHasActivation ? BodyActivation[LocalIdx] : -1.f);
				bAllFinite = bAllFinite && FMath::IsFinite(X.X) && FMath::IsFinite(X.Y) && FMath::IsFinite(X.Z);
			}
		}

		// Serialize the stage write against game-thread scrub reads so finished frames stay viewable mid-bake.
		FScopeLock StageLock(&CacheUSDStageCS);

		PrimitiveStage->MinTime = FMath::Min((double)InTime, PrimitiveStage->MinTime);
		PrimitiveStage->MaxTime = FMath::Max((double)InTime, PrimitiveStage->MaxTime);

		// Do not early-return on write failure; the stop-on-explosion check below must still run.
		const bool bWriteOk = UE::ChaosCachingUSD::WritePoints(PrimitiveStage->MonolithStage, PrimitiveStage->PrimPath, InTime, Points, Vels, ::Chaos::FRange(0, Points.Num()));
		if (!bWriteOk)
		{
			UE_LOGF(LogChaosDeformableCache, Error, "Failed to write points '%ls' at time %g to file: '%ls'", *PrimitiveStage->PrimPath, InTime, *PrimitiveStage->FilePath);
		}
		else
		{
			const uint64 NumTimeSamples = UE::ChaosCachingUSD::GetNumTimeSamples(PrimitiveStage->MonolithStage, PrimitiveStage->PrimPath, UE::ChaosCachingUSD::GetPointsAttrName());
			const int32 SaveFrequency = UE::ChaosCachingUSD::GetCacheSaveFrequencyUSD();
			if (SaveFrequency >= 1 && NumTimeSamples % SaveFrequency == 0)
			{
				UE::ChaosCachingUSD::SaveStage(PrimitiveStage->MonolithStage, PrimitiveStage->MinTime, PrimitiveStage->MaxTime);
			}
		}

		// Write the muscle-activation channel 1-1 with points, only when a muscle soft body is present, so playback and the debug-draw mode can read it back.
		if (bWriteOk && bAnyMuscle)
		{
			if (!UE::ChaosCachingUSD::WriteActivations(PrimitiveStage->MonolithStage, PrimitiveStage->PrimPath, InTime, Activations, ::Chaos::FRange(0, Activations.Num())))
			{
				UE_LOGF(LogChaosDeformableCache, Error, "Failed to write activations '%ls' at time %g to file: '%ls'", *PrimitiveStage->PrimPath, InTime, *PrimitiveStage->FilePath);
			}
		}
#else
		const bool bAllFinite = ::Chaos::FDeformableCacheSchema::RecordPostSolve(*Proxy->GetSolver(), *Proxy, OutFrame, InTime);
#endif // USE_USD_SDK && DO_USD_CACHING

		// Stop after this kept frame once the sim explodes (non-finite, or Gauss-Seidel clamping more than the dx-failure threshold).
		const int32 GSDxFailures = CountGSDxFailures(*Proxy->GetSolver());
		if ((!bAllFinite || GSDxFailures > GMaxGSDxFailuresBeforeStop) && bStopCacheOnNonFinite)
		{
			bRecordingShouldStop = true;
		}
	}

	void FDeformableComponentCacheAdapter::Playback_PreSolve(UPrimitiveComponent* InComponent, UChaosCache* InCache, ::Chaos::FReal InTime, FPlaybackTickRecord& TickRecord, TArray<::Chaos::TPBDRigidParticleHandle<::Chaos::FReal, 3>*>& /*OutUpdatedRigids*/) const
	{
		FDeformableSimulationProxy* Proxy = GetProxy(InComponent);
		if (!Proxy || !Proxy->GetSolver())
		{
			return;
		}

		// Called from the solver pre-solve inside the step, so the frame is written into the solver right away
#if USE_USD_SDK && DO_USD_CACHING
		FDeformableCacheFrame CacheFrame;
		TArray<float> ParticleActivations;
		if (ReadUSDCacheFrame(InComponent, InCache, InTime, CacheFrame, ParticleActivations))
		{
			Proxy->ApplyCacheFrameDuringStep(CacheFrame);
			Proxy->ApplyCacheParticleActivations(ParticleActivations);
		}
#else
		if (!InCache)
		{
			return;
		}
		FDeformableCacheFrame CacheFrame;
		::Chaos::FDeformableCacheSchema::LoadCacheFrame(*InCache, TickRecord, CacheFrame);
		Proxy->ApplyCacheFrameDuringStep(CacheFrame);
#endif // USE_USD_SDK && DO_USD_CACHING
	}

	void FDeformableComponentCacheAdapter::WaitForSolverTasks(UPrimitiveComponent* InComponent) const
	{
		if (FDeformableSimulationProxy* Proxy = GetProxy(InComponent))
		{
			Proxy->CompleteParallelSimulation_GameThread();
		}
	}

	void FDeformableComponentCacheAdapter::Finalize()
	{
#if USE_USD_SDK && DO_USD_CACHING
		for (TPair<UPrimitiveComponent*, FPrimitiveStage>& PrimitiveStage : PrimitiveStages)
		{
			if (PrimitiveStage.Value.MonolithStage)
			{
				if (!bReadOnly)
				{
					UE::ChaosCachingUSD::SaveStage(PrimitiveStage.Value.MonolithStage, PrimitiveStage.Value.MinTime, PrimitiveStage.Value.MaxTime);
				}
				UE::ChaosCachingUSD::CloseStage(PrimitiveStage.Value.MonolithStage);
				PrimitiveStage.Value.MonolithStage = UE::FUsdStage();
			}
		}
		PrimitiveStages.Reset();
#endif // USE_USD_SDK && DO_USD_CACHING
	}

#if USE_USD_SDK && DO_USD_CACHING
	void FDeformableComponentCacheAdapter::PublishUSDRecordedRange(UChaosCache* InCache, const FPrimitiveStage& PrimitiveStage) const
	{
		uint32 NumFrames = 0;
		float Duration = 0.0f;
		if (InCache && UE::ChaosCachingUSD::ReadRecordedExtent(PrimitiveStage.MonolithStage, PrimitiveStage.PrimPath, NumFrames, Duration))
		{
			InCache->SetExternalRecordedRange(NumFrames, Duration);
		}
	}

	void FDeformableComponentCacheAdapter::FinalizeComponent(UPrimitiveComponent* InComponent, UChaosCache* InCache)
	{
		// Publish the full USD extent because the binary cache only counts this session's re-recorded frames after a partial restart.
		const FPrimitiveStage* PrimitiveStage = PrimitiveStages.Find(InComponent);
		if (!InCache || !PrimitiveStage)
		{
			return;
		}

		FScopeLock StageLock(&CacheUSDStageCS);
		PublishUSDRecordedRange(InCache, *PrimitiveStage);
	}

	bool FDeformableComponentCacheAdapter::ReadUSDCacheFrame(UPrimitiveComponent* InComponent, UChaosCache* InCache, ::Chaos::FReal TargetTime, FDeformableCacheFrame& CacheFrame, TArray<float>& ParticleActivations) const
	{
		const FPrimitiveStage* PrimitiveStage = PrimitiveStages.Find(InComponent);
		if (!PrimitiveStage || !PrimitiveStage->MonolithStage)
		{
			return false;
		}

		{
			FScopedUsdAllocs UsdAllocs;

			// Hold the stage lock across the whole read (both bracketing samples) so the writer cannot mutate the layer mid-read.
			FScopeLock StageLock(&CacheUSDStageCS);

			double Prev = -TNumericLimits<double>::Max();
			double Next = -TNumericLimits<double>::Max();
			if (!UE::ChaosCachingUSD::GetBracketingTimeSamples(PrimitiveStage->MonolithStage, PrimitiveStage->PrimPath, UE::ChaosCachingUSD::GetPointsAttrName(), TargetTime, &Prev, &Next))
			{
				return false;
			}

			pxr::VtArray<pxr::GfVec3f> Points0, Vels0;
			if (!UE::ChaosCachingUSD::ReadPoints(PrimitiveStage->MonolithStage, PrimitiveStage->PrimPath, Prev, Points0, Vels0))
			{
				UE_LOGF(LogChaosDeformableCache, Error, "Failed to read points '%ls' at time %g from file: '%ls'", *PrimitiveStage->PrimPath, Prev, *PrimitiveStage->FilePath);
				return false;
			}

			// Read this frame's cached muscle activation (nearest sample) so the muscle-activation debug draw can color the mesh during playback; empty for cloth-only caches.
			pxr::VtArray<float> Activations0;
			UE::ChaosCachingUSD::ReadMuscleActivation(PrimitiveStage->MonolithStage, PrimitiveStage->PrimPath, Prev, Activations0);
			ParticleActivations.Append(Activations0.cdata(), (int32)Activations0.size());

			// Exact hit, or clamped before/after the time range: use the single bracketing sample directly. Otherwise blend the two samples.
			pxr::VtArray<pxr::GfVec3f> Points1, Vels1;
			double Alpha = 0.;
			if (!FMath::IsNearlyEqual(Prev, Next))
			{
				if (!UE::ChaosCachingUSD::ReadPoints(PrimitiveStage->MonolithStage, PrimitiveStage->PrimPath, Next, Points1, Vels1) || Points0.size() != Points1.size())
				{
					UE_LOGF(LogChaosDeformableCache, Error, "Failed to read points '%ls' at time %g from file: '%ls'", *PrimitiveStage->PrimPath, Next, *PrimitiveStage->FilePath);
					return false;
				}
				const double Duration = Next - Prev;
				Alpha = Duration > UE_SMALL_NUMBER ? (TargetTime - Prev) / Duration : 0.5;
			}
			const bool bBlend = Alpha > 0.;
			const bool bHasVelocities = Vels0.size() == Points0.size() && (!bBlend || Vels1.size() == Points1.size());

			// The particles are recorded in the cache schema order, so the cache index is the global particle index
			const int32 NumCachedParticles = (int32)Points0.size();
			CacheFrame.CacheIndices.SetNumUninitialized(NumCachedParticles);
			CacheFrame.CachedPositions.SetNumUninitialized(NumCachedParticles);
			CacheFrame.CachedVelocities.SetNumUninitialized(bHasVelocities ? NumCachedParticles : 0);
			for (int32 CachedIdx = 0; CachedIdx < NumCachedParticles; ++CachedIdx)
			{
				const pxr::GfVec3f Position = bBlend ? (1.0 - Alpha) * Points0.cdata()[CachedIdx] + Alpha * Points1.cdata()[CachedIdx] : Points0.cdata()[CachedIdx];
				CacheFrame.CacheIndices[CachedIdx] = CachedIdx;
				CacheFrame.CachedPositions[CachedIdx].Set(Position[0], Position[1], Position[2]);
				if (bHasVelocities)
				{
					const pxr::GfVec3f Velocity = bBlend ? (1.0 - Alpha) * Vels0.cdata()[CachedIdx] + Alpha * Vels1.cdata()[CachedIdx] : Vels0.cdata()[CachedIdx];
					CacheFrame.CachedVelocities[CachedIdx].Set(Velocity[0], Velocity[1], Velocity[2]);
				}
			}
		}

		// The reference transforms are stored in the Chaos Cache, recordings without them play back in solver space
		if (InCache)
		{
			::Chaos::FDeformableCacheSchema::LoadReferenceTransforms(*InCache, TargetTime, CacheFrame);
		}
		return true;
	}

	void FDeformableComponentCacheAdapter::LoadStateForRestartUSD(UPrimitiveComponent* InComponent, ::Chaos::FReal RestartTime) const
	{
		FDeformableSimulationProxy* Proxy = GetProxy(InComponent);
		const FPrimitiveStage* PrimitiveStage = PrimitiveStages.Find(InComponent);
		if (!Proxy || !Proxy->GetSolver() || !PrimitiveStage || !PrimitiveStage->MonolithStage)
		{
			return;
		}

		::Chaos::Softs::FUnifiedDeformableSolver& Solver = *Proxy->GetSolver();

		FScopedUsdAllocs UsdAllocs;
		double Prev = -TNumericLimits<double>::Max();
		double Next = -TNumericLimits<double>::Max();
		if (!UE::ChaosCachingUSD::GetBracketingTimeSamples(PrimitiveStage->MonolithStage, PrimitiveStage->PrimPath, UE::ChaosCachingUSD::GetPointsAttrName(), RestartTime, &Prev, &Next))
		{
			return;
		}

		pxr::VtArray<pxr::GfVec3f> Points, Vels;
		if (!UE::ChaosCachingUSD::ReadPoints(PrimitiveStage->MonolithStage, PrimitiveStage->PrimPath, Prev, Points, Vels))
		{
			UE_LOGF(LogChaosDeformableCache, Error, "Failed to read restart points '%ls' at time %g from file: '%ls'", *PrimitiveStage->PrimPath, Prev, *PrimitiveStage->FilePath);
			return;
		}

		// Cached point N maps back to its recorded particle through the ranges, in the deformable order RecordPostSolve uses
		TArray<UE::Chaos::Deformable::FDeformableCacheParticleRange> ParticleRanges;
		TArray<int32> RangeIds;
		::Chaos::FDeformableCacheSchema::GetParticleRanges(Solver, ParticleRanges, RangeIds);

		// Not rebased onto the current reference transform, so a restart is only exact while the reference bone rotation matches the recording
		// The next substep's initial guess recomputes P from X and V, so only X and V need to be seeded here.
		const int32 NumPoints = (int32)Points.size();
		const bool bHasVelocity = Vels.size() == Points.size();
		for (int32 RangeIndex = 0; RangeIndex < ParticleRanges.Num(); ++RangeIndex)
		{
			const UE::Chaos::Deformable::FDeformableCacheParticleRange& ParticleRange = ParticleRanges[RangeIndex];
			TArrayView<::Chaos::Softs::FSolverVec3> Xs = Solver.GetParticleXsView(RangeIds[RangeIndex]);
			TArrayView<::Chaos::Softs::FSolverVec3> Vs = Solver.GetParticleVsView(RangeIds[RangeIndex]);
			const int32 NumLocal = FMath::Min(ParticleRange.Num, NumPoints - ParticleRange.Offset);
			for (int32 LocalIdx = 0; LocalIdx < NumLocal; ++LocalIdx)
			{
				const int32 CachedIdx = ParticleRange.Offset + LocalIdx;
				const pxr::GfVec3f& Position = Points.cdata()[CachedIdx];
				Xs[LocalIdx].Set(Position[0], Position[1], Position[2]);
				if (bHasVelocity)
				{
					const pxr::GfVec3f& Velocity = Vels.cdata()[CachedIdx];
					Vs[LocalIdx].Set(Velocity[0], Velocity[1], Velocity[2]);
				}
				else
				{
					Vs[LocalIdx] = ::Chaos::Softs::FSolverVec3::ZeroVector;
				}
			}
		}
	}

#endif // USE_USD_SDK && DO_USD_CACHING

	UDeformableComponent* FDeformableComponentCacheAdapter::GetDeformableComponent(UPrimitiveComponent* InComponent) const
	{
		return Cast<UDeformableComponent>(InComponent);
	}

	FDeformableSimulationProxy* FDeformableComponentCacheAdapter::GetProxy(UPrimitiveComponent* InComponent) const
	{
		if (UDeformableComponent* DeformableComponent = GetDeformableComponent(InComponent))
		{
			return static_cast<FDeformableSimulationProxy*>(DeformableComponent->GetSimulationProxy());
		}
		return nullptr;
	}
}
