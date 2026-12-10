// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Chaos/Real.h"
#include "ChaosDeformableBase/DeformableCacheFrame.h"
#include "UObject/NameTypes.h"

struct FCacheEvaluationContext;
struct FPendingFrameWrite;
struct FPlaybackTickRecord;
class UChaosCache;

namespace Chaos::Softs
{
	class FUnifiedDeformableSolver;
}

namespace UE::Chaos::Deformable
{
	class FDeformableSimulationProxy;
}

namespace Chaos
{
	// Records and replays ChaosDeformable simulations to UChaosCache (zero-manifest identity: particles streamed in Proxy.Deformables order, playback iterating the same way and aborting on out-of-bounds), mirroring FClothingCacheSchema on FUnifiedDeformableSolver.
	struct FDeformableCacheSchema
	{
		// Cached particle positions.
		inline static const FName PositionXName = TEXT("PositionX");
		inline static const FName PositionYName = TEXT("PositionY");
		inline static const FName PositionZName = TEXT("PositionZ");

		// Cached post-solve velocities; absent in legacy caches, where LoadStateForRestart falls back to finite-difference.
		inline static const FName VelocityXName = TEXT("VelocityX");
		inline static const FName VelocityYName = TEXT("VelocityY");
		inline static const FName VelocityZName = TEXT("VelocityZ");

		// Per-group reference-space transform; stored so playback can re-base cached positions into the current reference frame, mirroring FClothingCacheSchema.
		inline static const FName ReferenceTransformsName = TEXT("DeformableReferenceTransform");

		// Returns false if any recorded position was non-finite (the simulation exploded); the frame is still written.
		static bool RecordPostSolve(
			::Chaos::Softs::FUnifiedDeformableSolver& Solver,
			const UE::Chaos::Deformable::FDeformableSimulationProxy& Proxy,
			FPendingFrameWrite& OutFrame,
			FReal InTime);

		// Records the per-group reference-space transforms only, for recordings that store the particles elsewhere (USD).
		static void RecordReferenceTransforms(
			::Chaos::Softs::FUnifiedDeformableSolver& Solver,
			FPendingFrameWrite& OutFrame);

		// Evaluates the per-group reference-space transforms at InTime into the frame, for recordings that store the particles elsewhere (USD).
		static void LoadReferenceTransforms(
			UChaosCache& InCache,
			FReal InTime,
			UE::Chaos::Deformable::FDeformableCacheFrame& OutCacheFrame);

		// Evaluates the cache with the playback tick record into a frame for the proxy to apply (live playback). Cache indices are the recorded global particle indices.
		static void LoadCacheFrame(
			UChaosCache& InCache,
			FPlaybackTickRecord& TickRecord,
			UE::Chaos::Deformable::FDeformableCacheFrame& OutCacheFrame);

		// Evaluates the cache at InTime into a frame for the proxy to apply (scrub and restart preview).
		static void LoadCacheFrame(
			UChaosCache& InCache,
			FReal InTime,
			UE::Chaos::Deformable::FDeformableCacheFrame& OutCacheFrame);

		// Writes X plus cached (or finite-difference fallback) V into solver particles for a continuous live-sim resume.
		static void LoadStateForRestart(
			UChaosCache& InCache,
			FReal CurrentTime,
			FReal PreviousTime,
			float DtForEncoding,
			::Chaos::Softs::FUnifiedDeformableSolver& Solver);

		static bool CacheIsValidForPlayback(UChaosCache* InCache);

		/**
		 * The global particle ranges of the deformables at their current LOD, in the order RecordPostSolve streams them.
		 * @param OutRangeIds The solver particle range id of each range.
		 */
		static void GetParticleRanges(
			const ::Chaos::Softs::FUnifiedDeformableSolver& Solver,
			TArray<UE::Chaos::Deformable::FDeformableCacheParticleRange>& OutRanges,
			TArray<int32>& OutRangeIds);

		/** Current reference transform of a simulation group, or null. */
		static const FTransform* FindReferenceTransform(const ::Chaos::Softs::FUnifiedDeformableSolver& Solver, int32 GroupId);
	};
}
