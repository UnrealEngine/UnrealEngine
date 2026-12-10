// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/DeformableCacheSchema.h"

#include "Chaos/CacheManagerActor.h"
#include "Chaos/ChaosCache.h"
#include "ChaosUnifiedDeformableSolver/ChaosDeformableSimulationBase.h"
#include "ChaosUnifiedDeformableSolver/ChaosUnifiedDeformableSolver.h"

namespace Chaos
{
	namespace
	{
		// The recorded reference transform per simulation group, stored as named transforms numbered by group id
		void ExtractReferenceTransforms(const FCacheEvaluationResult& EvaluatedResult, UE::Chaos::Deformable::FDeformableCacheFrame& OutCacheFrame)
		{
			for (const TPair<FName, FTransform>& NamedTransform : EvaluatedResult.NamedTransforms)
			{
				if (NamedTransform.Key.IsEqual(FDeformableCacheSchema::ReferenceTransformsName, ENameCase::CaseSensitive, false))
				{
					OutCacheFrame.CachedReferenceSpaceTransforms.Add(NamedTransform.Key.GetNumber(), NamedTransform.Value);
				}
			}
		}
	}

	void FDeformableCacheSchema::RecordReferenceTransforms(
		Softs::FUnifiedDeformableSolver& Solver,
		FPendingFrameWrite& OutFrame)
	{
		for (const FDeformableSimulationBase* Deformable : Solver.GetDeformables())
		{
			if (Deformable && Deformable->GetParticleRangeId() != INDEX_NONE)
			{
				// Store the reference-space transform so playback can re-base positions into the current reference frame.
				OutFrame.PendingNamedTransformData.Add(FName(ReferenceTransformsName, Deformable->GetGroupId()), Deformable->GetReferenceSpaceTransform());
			}
		}
	}

	void FDeformableCacheSchema::LoadReferenceTransforms(
		UChaosCache& InCache,
		FReal InTime,
		UE::Chaos::Deformable::FDeformableCacheFrame& OutCacheFrame)
	{
		FPlaybackTickRecord TickRecord;
		TickRecord.SetLastTime(static_cast<float>(InTime));
		TickRecord.SetDt(0.f);

		FCacheEvaluationContext Context(TickRecord);
		Context.bEvaluateTransform = false;
		Context.bEvaluateCurves = false;
		Context.bEvaluateEvents = false;
		Context.bEvaluateChannels = false;
		Context.bEvaluateNamedTransforms = true;

		const FCacheEvaluationResult EvaluatedResult = InCache.Evaluate(Context, nullptr);
		ExtractReferenceTransforms(EvaluatedResult, OutCacheFrame);
	}

	bool FDeformableCacheSchema::RecordPostSolve(
		Softs::FUnifiedDeformableSolver& Solver,
		const UE::Chaos::Deformable::FDeformableSimulationProxy& /*Proxy*/,
		FPendingFrameWrite& OutFrame,
		FReal /*InTime*/)
	{
		RecordReferenceTransforms(Solver, OutFrame);

		TArray<float> PendingPX, PendingPY, PendingPZ;
		TArray<float> PendingVX, PendingVY, PendingVZ;
		TArray<int32>& PendingID = OutFrame.PendingChannelsIndices;

		bool bAllFinite = true;
		int32 GlobalIndex = 0;
		for (const FDeformableSimulationBase* Deformable : Solver.GetDeformables())
		{
			if (!Deformable)
			{
				continue;
			}
			const int32 RangeId = Deformable->GetParticleRangeId();
			if (RangeId == INDEX_NONE)
			{
				continue;
			}

			const TConstArrayView<Softs::FSolverVec3> Xs = Solver.GetParticleXsView(RangeId);
			const TConstArrayView<Softs::FSolverVec3> Vs = Solver.GetParticleVsView(RangeId);
			const int32 NumParticles = Xs.Num();

			PendingID.Reserve(PendingID.Num() + NumParticles);
			PendingPX.Reserve(PendingPX.Num() + NumParticles);
			PendingPY.Reserve(PendingPY.Num() + NumParticles);
			PendingPZ.Reserve(PendingPZ.Num() + NumParticles);
			PendingVX.Reserve(PendingVX.Num() + NumParticles);
			PendingVY.Reserve(PendingVY.Num() + NumParticles);
			PendingVZ.Reserve(PendingVZ.Num() + NumParticles);

			for (int32 LocalIdx = 0; LocalIdx < NumParticles; ++LocalIdx)
			{
				const Softs::FSolverVec3& X = Xs[LocalIdx];
				const Softs::FSolverVec3 V = Vs.IsValidIndex(LocalIdx) ? Vs[LocalIdx] : Softs::FSolverVec3::ZeroVector;
				PendingID.Add(GlobalIndex++);
				PendingPX.Add(X.X);
				PendingPY.Add(X.Y);
				PendingPZ.Add(X.Z);
				PendingVX.Add(V.X);
				PendingVY.Add(V.Y);
				PendingVZ.Add(V.Z);
				bAllFinite = bAllFinite && FMath::IsFinite(X.X) && FMath::IsFinite(X.Y) && FMath::IsFinite(X.Z);
			}
		}

		OutFrame.PendingChannelsData.Add(PositionXName, MoveTemp(PendingPX));
		OutFrame.PendingChannelsData.Add(PositionYName, MoveTemp(PendingPY));
		OutFrame.PendingChannelsData.Add(PositionZName, MoveTemp(PendingPZ));
		OutFrame.PendingChannelsData.Add(VelocityXName, MoveTemp(PendingVX));
		OutFrame.PendingChannelsData.Add(VelocityYName, MoveTemp(PendingVY));
		OutFrame.PendingChannelsData.Add(VelocityZName, MoveTemp(PendingVZ));

		return bAllFinite;
	}

	void FDeformableCacheSchema::LoadCacheFrame(
		UChaosCache& InCache,
		FPlaybackTickRecord& TickRecord,
		UE::Chaos::Deformable::FDeformableCacheFrame& OutCacheFrame)
	{
		OutCacheFrame.Reset();

		FCacheEvaluationContext Context(TickRecord);
		Context.bEvaluateTransform = false;
		Context.bEvaluateCurves = false;
		Context.bEvaluateEvents = false;
		Context.bEvaluateChannels = true;
		Context.bEvaluateNamedTransforms = true;

		const FCacheEvaluationResult EvaluatedResult = InCache.Evaluate(Context, nullptr);

		const TArray<float>* const PendingPX = EvaluatedResult.Channels.Find(PositionXName);
		const TArray<float>* const PendingPY = EvaluatedResult.Channels.Find(PositionYName);
		const TArray<float>* const PendingPZ = EvaluatedResult.Channels.Find(PositionZName);
		if (!PendingPX || !PendingPY || !PendingPZ)
		{
			return;
		}
		const TArray<float>* const PendingVX = EvaluatedResult.Channels.Find(VelocityXName);
		const TArray<float>* const PendingVY = EvaluatedResult.Channels.Find(VelocityYName);
		const TArray<float>* const PendingVZ = EvaluatedResult.Channels.Find(VelocityZName);
		const bool bHasVelocities = PendingVX && PendingVY && PendingVZ;

		const int32 NumCachedParticles = EvaluatedResult.ParticleIndices.Num();
		OutCacheFrame.CacheIndices = EvaluatedResult.ParticleIndices;
		OutCacheFrame.CachedPositions.SetNumUninitialized(NumCachedParticles);
		OutCacheFrame.CachedVelocities.SetNumUninitialized(bHasVelocities ? NumCachedParticles : 0);
		for (int32 ParticleIdx = 0; ParticleIdx < NumCachedParticles; ++ParticleIdx)
		{
			OutCacheFrame.CachedPositions[ParticleIdx].Set((*PendingPX)[ParticleIdx], (*PendingPY)[ParticleIdx], (*PendingPZ)[ParticleIdx]);
			if (bHasVelocities)
			{
				OutCacheFrame.CachedVelocities[ParticleIdx].Set((*PendingVX)[ParticleIdx], (*PendingVY)[ParticleIdx], (*PendingVZ)[ParticleIdx]);
			}
		}

		ExtractReferenceTransforms(EvaluatedResult, OutCacheFrame);
	}

	void FDeformableCacheSchema::LoadCacheFrame(
		UChaosCache& InCache,
		FReal InTime,
		UE::Chaos::Deformable::FDeformableCacheFrame& OutCacheFrame)
	{
		FPlaybackTickRecord TickRecord;
		TickRecord.SetLastTime(static_cast<float>(InTime));
		TickRecord.SetDt(0.f);
		LoadCacheFrame(InCache, TickRecord, OutCacheFrame);
	}

	void FDeformableCacheSchema::LoadStateForRestart(
		UChaosCache& InCache,
		FReal CurrentTime,
		FReal PreviousTime,
		float DtForEncoding,
		Softs::FUnifiedDeformableSolver& Solver)
	{
		// Refresh the (sim-updated) reference-space transforms; the sim step is skipped on the cache-load path.
		Solver.RefreshReferenceSpaceTransforms();

		TArray<UE::Chaos::Deformable::FDeformableCacheParticleRange> ParticleRanges;
		TArray<int32> RangeIds;
		GetParticleRanges(Solver, ParticleRanges, RangeIds);

		// Two evaluations: current X for the seed, previous X for finite-difference V.
		auto EvaluatePositions = [&InCache](FReal Time, const TArray<float>*& OutPX, const TArray<float>*& OutPY, const TArray<float>*& OutPZ, FCacheEvaluationResult& OutResult)
		{
			FPlaybackTickRecord LocalRecord;
			LocalRecord.SetLastTime(static_cast<float>(Time));
			LocalRecord.SetDt(0.f);
			FCacheEvaluationContext Context(LocalRecord);
			Context.bEvaluateTransform = false;
			Context.bEvaluateCurves = false;
			Context.bEvaluateEvents = false;
			Context.bEvaluateChannels = true;
			Context.bEvaluateNamedTransforms = true;
			OutResult = InCache.Evaluate(Context, nullptr);
			OutPX = OutResult.Channels.Find(PositionXName);
			OutPY = OutResult.Channels.Find(PositionYName);
			OutPZ = OutResult.Channels.Find(PositionZName);
		};

		FCacheEvaluationResult CurrentResult;
		FCacheEvaluationResult PreviousResult;
		const TArray<float>* CurPX = nullptr;
		const TArray<float>* CurPY = nullptr;
		const TArray<float>* CurPZ = nullptr;
		const TArray<float>* PrevPX = nullptr;
		const TArray<float>* PrevPY = nullptr;
		const TArray<float>* PrevPZ = nullptr;

		EvaluatePositions(CurrentTime, CurPX, CurPY, CurPZ, CurrentResult);
		if (!CurPX || !CurPY || !CurPZ)
		{
			return;
		}

		// Prefer the cached post-solve velocity; fall back to finite-difference for legacy position-only caches.
		const TArray<float>* CurVX = CurrentResult.Channels.Find(VelocityXName);
		const TArray<float>* CurVY = CurrentResult.Channels.Find(VelocityYName);
		const TArray<float>* CurVZ = CurrentResult.Channels.Find(VelocityZName);
		const bool bHasStoredVelocity = CurVX && CurVY && CurVZ;

		const bool bHasValidPrevious = !bHasStoredVelocity && (PreviousTime > 0.f) && (DtForEncoding > UE_SMALL_NUMBER) && (PreviousTime < CurrentTime);
		if (bHasValidPrevious)
		{
			EvaluatePositions(PreviousTime, PrevPX, PrevPY, PrevPZ, PreviousResult);
		}

		const int32 NumCachedParticles = CurrentResult.ParticleIndices.Num();
		const Softs::FSolverReal InvDt = (bHasValidPrevious && PrevPX && PrevPY && PrevPZ)
			? Softs::FSolverReal(1.f) / Softs::FSolverReal(DtForEncoding)
			: Softs::FSolverReal(0.f);

		// Gather the cached X and V into a cache frame, so the shared rebase applies the same reference rotation change as playback
		UE::Chaos::Deformable::FDeformableCacheFrame CacheFrame;
		CacheFrame.CacheIndices = CurrentResult.ParticleIndices;
		CacheFrame.CachedPositions.SetNumUninitialized(NumCachedParticles);
		CacheFrame.CachedVelocities.SetNumUninitialized(NumCachedParticles);
		for (int32 ParticleIdx = 0; ParticleIdx < NumCachedParticles; ++ParticleIdx)
		{
			const Softs::FSolverVec3 CurX((*CurPX)[ParticleIdx], (*CurPY)[ParticleIdx], (*CurPZ)[ParticleIdx]);
			Softs::FSolverVec3 V = Softs::FSolverVec3::ZeroVector;
			if (bHasStoredVelocity)
			{
				V = Softs::FSolverVec3((*CurVX)[ParticleIdx], (*CurVY)[ParticleIdx], (*CurVZ)[ParticleIdx]);
			}
			else if (InvDt > 0.f && PrevPX && PrevPY && PrevPZ && PreviousResult.ParticleIndices.IsValidIndex(ParticleIdx) && PreviousResult.ParticleIndices[ParticleIdx] == CurrentResult.ParticleIndices[ParticleIdx])
			{
				const Softs::FSolverVec3 PrevX((*PrevPX)[ParticleIdx], (*PrevPY)[ParticleIdx], (*PrevPZ)[ParticleIdx]);
				V = (CurX - PrevX) * InvDt;
			}
			CacheFrame.CachedPositions[ParticleIdx] = FVector(CurX);
			CacheFrame.CachedVelocities[ParticleIdx] = FVector(V);
		}
		ExtractReferenceTransforms(CurrentResult, CacheFrame);

		UE::Chaos::Deformable::RebaseCacheFrame(CacheFrame, ParticleRanges,
			[&Solver](int32 GroupId) { return FindReferenceTransform(Solver, GroupId); });

		// The next substep's initial guess recomputes P from X and V, so only X and V need to be set here.
		for (int32 ParticleIdx = 0; ParticleIdx < NumCachedParticles; ++ParticleIdx)
		{
			const int32 GlobalIdx = CacheFrame.CacheIndices[ParticleIdx];
			const int32 RangeIndex = UE::Chaos::Deformable::FindCacheParticleRange(ParticleRanges, GlobalIdx);
			if (RangeIndex != INDEX_NONE)
			{
				const int32 LocalIdx = GlobalIdx - ParticleRanges[RangeIndex].Offset;
				Solver.GetParticleXsView(RangeIds[RangeIndex])[LocalIdx] = Softs::FSolverVec3(CacheFrame.CachedPositions[ParticleIdx]);
				Solver.GetParticleVsView(RangeIds[RangeIndex])[LocalIdx] = Softs::FSolverVec3(CacheFrame.CachedVelocities[ParticleIdx]);
			}
		}
	}

	void FDeformableCacheSchema::GetParticleRanges(
		const Softs::FUnifiedDeformableSolver& Solver,
		TArray<UE::Chaos::Deformable::FDeformableCacheParticleRange>& OutRanges,
		TArray<int32>& OutRangeIds)
	{
		OutRanges.Reset();
		OutRangeIds.Reset();
		int32 Offset = 0;
		for (const FDeformableSimulationBase* const Deformable : Solver.GetDeformables())
		{
			const int32 RangeId = Deformable ? Deformable->GetParticleRangeId() : INDEX_NONE;
			if (RangeId == INDEX_NONE)
			{
				continue;
			}
			const int32 NumParticles = Solver.GetParticleXsView(RangeId).Num();
			OutRanges.Add({ Offset, NumParticles, (int32)Deformable->GetGroupId() });
			OutRangeIds.Add(RangeId);
			Offset += NumParticles;
		}
	}

	const FTransform* FDeformableCacheSchema::FindReferenceTransform(const Softs::FUnifiedDeformableSolver& Solver, int32 GroupId)
	{
		for (const FDeformableSimulationBase* const Deformable : Solver.GetDeformables())
		{
			if (Deformable && (int32)Deformable->GetGroupId() == GroupId)
			{
				return &Deformable->GetReferenceSpaceTransform();
			}
		}
		return nullptr;
	}

	bool FDeformableCacheSchema::CacheIsValidForPlayback(UChaosCache* InCache)
	{
		return InCache && InCache->ChannelCurveToParticle.Num() > 0;
	}
}
