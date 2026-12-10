// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Ray.h"
#include "Math/Vector.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderPosedPositions.h"
#include "Templates/PimplPtr.h"
#include "Tools/TattooBuilder/Picking/ICharacterTattooBuilderPicker.h"

/**
 * CPU backend: posed positions from FCharacterTattooBuilderPosedPositions, a FCharacterTattooBuilderTriangleTree per
 * surface over the posed triangles, slab ray-AABB traversal, candidates in index order (prototype tie-break), Möller–Trumbore (picker hit contract).
 * Pick() is synchronous on the newest positions; a pose change keeps answering on the previous positions until the new ones land.
 */
class FCharacterTattooBuilderCPUPicker : public ICharacterTattooBuilderPicker
{
public:
	FCharacterTattooBuilderCPUPicker();
	virtual ~FCharacterTattooBuilderCPUPicker() override;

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

	/** Every triangle of every surface tested in order, no BVH (Picking.CpuMatchesBruteForce reference). Current positions. */
	FCharacterTattooBuilderSurfaceHit PickBruteForce(const FRay& InRay) const;

	/** Cost of the last pick and pose rebuild (Benchmark.Picking). */
	FCharacterTattooBuilderPickTimings GetLastTimings() const;

	/**
	 * Hit-contract ray-triangle test (Möller–Trumbore, no back-face culling): false when |det| < 1e-10, the hit is outside the triangle or
	 * t <= 1e-6. OutBarycentric = (1 - u - v, u, v) for corners (A, B, C).
	 */
	static bool IntersectTriangle(const FVector3d& InOrigin, const FVector3d& InDirection, const FVector3d& InA, const FVector3d& InB, const FVector3d& InC,
		double& OutDistance, FVector3d& OutBarycentric);

private:
	/** Posed positions, last results, timings. */
	struct FImpl;
	TPimplPtr<FImpl> Impl;
};
