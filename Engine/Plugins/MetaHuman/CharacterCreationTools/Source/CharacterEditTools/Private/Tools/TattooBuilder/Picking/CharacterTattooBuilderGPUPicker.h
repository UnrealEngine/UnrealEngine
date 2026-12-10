// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Ray.h"
#include "Math/Vector.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderPosedPositions.h"
#include "Templates/PimplPtr.h"
#include "Tools/TattooBuilder/Picking/ICharacterTattooBuilderPicker.h"

/**
 * GPU backend: a compute ray cast (CETS AddTattooSkinRaycastPass) over the skinned vertex positions the
 * renderer already has (USkinnedMeshComponent GPU skin cache FCachedGeometry); otherwise AddTattooComputeSkinningPass skins the
 * bind-pose surface-data vertices (weights uploaded once per mesh, bone matrices per pose key). The ray cast runs over the surface-data
 * triangles with their corners mapped to render vertices through the runtime render binding (FCharacterTattooBuilderRenderBinding;
 * never the stored RenderVertexIndices / TriangleIds), so a hit's triangle is the surface-data triangle directly. Results are read back with FRHIGPUBufferReadback, polled in Tick (<= 1 frame late);
 * PickNow flushes (scripts, tests only). GetPosedPoint/GetPosedTriangle/PickLatestPose read the newest CPU posed positions (refreshed in
 * Tick, never waited for after the first query), else the reference pose.
 */
class FCharacterTattooBuilderGPUPicker : public ICharacterTattooBuilderPicker
{
public:
	FCharacterTattooBuilderGPUPicker();
	virtual ~FCharacterTattooBuilderGPUPicker() override;

	/** Whether this process can run the GPU picker (a renderer, the pick shaders compiled). */
	static bool IsAvailable();

	//~Begin ICharacterTattooBuilderPicker interface
	virtual ECharacterTattooBuilderBackend GetBackend() const override;
	virtual void SetSurfaces(TConstArrayView<FCharacterTattooBuilderPickSurface> InSurfaces) override;
	virtual void Tick() override;
	virtual bool Pick(uint64 InRequestId, const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit, uint64& OutResultRequestId) override;
	virtual FCharacterTattooBuilderSurfaceHit PickNow(const FRay& InRay) override;
	virtual bool PickLatestPose(const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit) override;
	virtual bool GetPosedPoint(const FPosedPointQuery& InQuery, FPosedPoint& OutPoint) const override;
	virtual bool GetPosedTriangle(FName InSurface, int32 InTriangle, TStaticArray<FVector, 3>& OutCorners) const override;
	virtual uint64 GetPoseKey() const override;
	//~End ICharacterTattooBuilderPicker interface

	/** Cost of the last pick and pose update (Benchmark.Picking). */
	FCharacterTattooBuilderPickTimings GetLastTimings() const;

	/** Number of PickNow calls so far (each waits for the GPU); interactive paths must not raise it (tests check this). */
	uint64 GetNumBlockingGPUWaits() const;

	/** Readbacks and timestamp queries created so far (both are recycled; tests check that picks reuse them). Read after FlushRenderingCommands. */
	uint64 GetNumReadbacksCreated() const;
	uint64 GetNumQueriesCreated() const;

private:
	/** Surfaces, GPU buffers, readbacks in flight, latest result. */
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
