// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderCPUPicker.h"

#include "CharacterEditToolsLog.h"
#include "HAL/PlatformTime.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "Tools/TattooBuilder/Picking/CharacterTattooBuilderPickingInternal.h"

namespace UE::CharacterEditTools::Tattoo::CPUPicker::Private
{
	/** Nearest hit of the ray on one posed surface over InCandidates (in order; a later candidate must be strictly nearer). */
	bool NearestOnSurface(const UE::CharacterEditTools::Tattoo::Picking::FPickTopology& InTopology, const FCharacterTattooBuilderPosedSurface& InPosed,
		const FVector3d& InOrigin, const FVector3d& InDirection, TConstArrayView<int32> InCandidates, int32& OutTriangle, double& OutDistance, FVector3d& OutBarycentric)
	{
		OutTriangle = INDEX_NONE;
		OutDistance = TNumericLimits<double>::Max();
		for (const int32 Triangle : InCandidates)
		{
			const FVector3d A(InPosed.Positions[InTopology.Indices[Triangle * 3]]);
			const FVector3d B(InPosed.Positions[InTopology.Indices[Triangle * 3 + 1]]);
			const FVector3d C(InPosed.Positions[InTopology.Indices[Triangle * 3 + 2]]);
			double Distance = 0.0;
			FVector3d Barycentric;
			if (FCharacterTattooBuilderCPUPicker::IntersectTriangle(InOrigin, InDirection, A, B, C, Distance, Barycentric) && Distance < OutDistance)
			{
				OutTriangle = Triangle;
				OutDistance = Distance;
				OutBarycentric = Barycentric;
			}
		}
		return OutTriangle != INDEX_NONE;
	}
}

struct FCharacterTattooBuilderCPUPicker::FImpl
{
	FCharacterTattooBuilderPosedPositions Positions;
	/** Surfaces in config order with their topology (the posed positions hold their own copy). */
	TArray<TPair<FName, TSharedPtr<const UE::CharacterEditTools::Tattoo::Picking::FPickTopology>>> Surfaces;
	FCharacterTattooBuilderPickTimings Timings;
	/** Pose key of the positions the last pick used. */
	uint64 LastPoseKey = 0;

	/** Nearest hit over every surface on the newest positions (bInBrute = every triangle, no BVH). */
	FCharacterTattooBuilderSurfaceHit Pick(const FRay& InRay, bool bInBrute) const
	{
		using namespace UE::CharacterEditTools::Tattoo::CPUPicker::Private;
		FCharacterTattooBuilderSurfaceHit Best;
		const FVector3d Origin = InRay.Origin;
		const FVector3d Direction = InRay.Direction.GetSafeNormal();
		if (Origin.ContainsNaN() || Direction.ContainsNaN() || Direction.IsNearlyZero())
		{
			return Best;
		}
		double BestDistance = TNumericLimits<double>::Max();
		TArray<int32> Candidates;
		for (const TPair<FName, TSharedPtr<const UE::CharacterEditTools::Tattoo::Picking::FPickTopology>>& Surface : Surfaces)
		{
			const TSharedPtr<const FCharacterTattooBuilderPosedSurface> Posed = Positions.GetLatest(Surface.Key);
			if (!Posed || Posed->Positions.Num() != Surface.Value->NumVertices())
			{
				continue;
			}
			// The positions are relative to the surface's origin: so is the ray (translation keeps the direction and the distances).
			const FVector3d LocalOrigin = Origin - Posed->Origin;
			if (bInBrute)
			{
				Candidates.Reset(Surface.Value->NumTriangles());
				for (int32 Triangle = 0; Triangle < Surface.Value->NumTriangles(); ++Triangle)
				{
					Candidates.Add(Triangle);
				}
			}
			else
			{
				// Ascending candidates: the prototype tie-break is index order.
				Posed->TriangleIndex.QueryRay(LocalOrigin, Direction, Candidates);
			}
			int32 Triangle = INDEX_NONE;
			double Distance = 0.0;
			FVector3d Barycentric;
			// Nearest over the surfaces; a tie keeps the earlier surface (prototype: body before face).
			if (NearestOnSurface(*Surface.Value, *Posed, LocalOrigin, Direction, Candidates, Triangle, Distance, Barycentric) && Distance < BestDistance)
			{
				BestDistance = Distance;
				Best = UE::CharacterEditTools::Tattoo::Picking::MakeHit(Surface.Key, *Surface.Value, Posed->Positions, Posed->bPosed, Triangle, Barycentric.Y,
					Barycentric.Z, FRay(LocalOrigin, Direction, /*bDirectionIsNormalized*/ true));
				Best.WorldPosition += Posed->Origin;
				Best.Distance = Distance;
			}
		}
		return Best;
	}
};

FCharacterTattooBuilderCPUPicker::FCharacterTattooBuilderCPUPicker()
	: Impl(MakePimpl<FImpl>())
{
}

FCharacterTattooBuilderCPUPicker::~FCharacterTattooBuilderCPUPicker() = default;

ECharacterTattooBuilderBackend FCharacterTattooBuilderCPUPicker::GetBackend() const
{
	return ECharacterTattooBuilderBackend::CPU;
}

void FCharacterTattooBuilderCPUPicker::SetSurfaces(TConstArrayView<FCharacterTattooBuilderPickSurface> InSurfaces)
{
	using namespace UE::CharacterEditTools::Tattoo::Picking;
	Impl->Surfaces.Reset();
	for (const FCharacterTattooBuilderPickSurface& Surface : InSurfaces)
	{
		if (!Surface.Data)
		{
			continue;
		}
		FText Error;
		const TConstArrayView<FVector3d> BindPositions = Surface.BindPose ? TConstArrayView<FVector3d>(Surface.BindPose->Positions) : TConstArrayView<FVector3d>();
		if (TSharedPtr<const FPickTopology> Topology = FPickTopology::Create(Surface.Data.Get(), BindPositions, Error))
		{
			Impl->Surfaces.Emplace(Surface.Surface, MoveTemp(Topology));
		}
	}
	Impl->Positions.SetSurfaces(InSurfaces);
	Impl->LastPoseKey = 0;
}

void FCharacterTattooBuilderCPUPicker::Tick()
{
	Impl->Positions.Tick();
}

bool FCharacterTattooBuilderCPUPicker::Pick(uint64 InRequestId, const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit, uint64& OutResultRequestId)
{
	// Synchronous on the newest published positions (a pose change answers on the previous pose until the rebuild lands).
	const double Start = FPlatformTime::Seconds();
	Impl->Positions.Tick();
	bool bAny = false;
	for (const TPair<FName, TSharedPtr<const UE::CharacterEditTools::Tattoo::Picking::FPickTopology>>& Surface : Impl->Surfaces)
	{
		bAny |= Impl->Positions.GetLatest(Surface.Key).IsValid();
	}
	if (!bAny)
	{
		OutHit = FCharacterTattooBuilderSurfaceHit();
		OutResultRequestId = 0;
		return false;
	}
	OutHit = Impl->Pick(InRay, /*bInBrute*/ false);
	OutResultRequestId = InRequestId;
	Impl->LastPoseKey = Impl->Positions.GetPoseKey();
	const FCharacterTattooBuilderPickTimings PoseTimings = Impl->Positions.GetLastTimings();
	Impl->Timings.GameThreadMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	Impl->Timings.RenderThreadMs = 0.0;
	Impl->Timings.GpuMs = 0.0;
	Impl->Timings.LatencyMs = Impl->Timings.GameThreadMs;
	Impl->Timings.PoseUpdateMs = PoseTimings.PoseUpdateMs;
	Impl->Timings.PoseKey = Impl->LastPoseKey;
	return true;
}

FCharacterTattooBuilderSurfaceHit FCharacterTattooBuilderCPUPicker::PickNow(const FRay& InRay)
{
	const double Start = FPlatformTime::Seconds();
	Impl->Positions.Flush();
	FCharacterTattooBuilderSurfaceHit Hit = Impl->Pick(InRay, /*bInBrute*/ false);
	Impl->LastPoseKey = Impl->Positions.GetPoseKey();
	const FCharacterTattooBuilderPickTimings PoseTimings = Impl->Positions.GetLastTimings();
	Impl->Timings.GameThreadMs = (FPlatformTime::Seconds() - Start) * 1000.0;
	Impl->Timings.RenderThreadMs = 0.0;
	Impl->Timings.GpuMs = 0.0;
	Impl->Timings.LatencyMs = Impl->Timings.GameThreadMs;
	Impl->Timings.PoseUpdateMs = PoseTimings.PoseUpdateMs;
	Impl->Timings.PoseKey = Impl->LastPoseKey;
	return Hit;
}

bool FCharacterTattooBuilderCPUPicker::PickLatestPose(const FRay& InRay, FCharacterTattooBuilderSurfaceHit& OutHit)
{
	// Non-blocking: the newest published positions. Only the very first query after SetSurfaces waits for them (CPU tasks, no GPU).
	bool bAny = false;
	for (const TPair<FName, TSharedPtr<const UE::CharacterEditTools::Tattoo::Picking::FPickTopology>>& Surface : Impl->Surfaces)
	{
		bAny |= Impl->Positions.GetLatest(Surface.Key).IsValid();
	}
	if (!bAny)
	{
		if (Impl->Surfaces.IsEmpty())
		{
			OutHit = FCharacterTattooBuilderSurfaceHit();
			return false;
		}
		Impl->Positions.Flush();
	}
	OutHit = Impl->Pick(InRay, /*bInBrute*/ false);
	return true;
}

bool FCharacterTattooBuilderCPUPicker::GetPosedPoint(const FPosedPointQuery& InQuery, FPosedPoint& OutPoint) const
{
	const TSharedPtr<const FCharacterTattooBuilderPosedSurface> Posed = Impl->Positions.GetLatest(InQuery.Surface);
	for (const TPair<FName, TSharedPtr<const UE::CharacterEditTools::Tattoo::Picking::FPickTopology>>& Surface : Impl->Surfaces)
	{
		if (Surface.Key != InQuery.Surface || !Posed || InQuery.Triangle < 0 || InQuery.Triangle >= Surface.Value->NumTriangles())
		{
			continue;
		}
		const TArray<int32>& Indices = Surface.Value->Indices;
		OutPoint.Position = Posed->Origin;
		FVector Normal = FVector::ZeroVector;
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			OutPoint.Position += FVector(Posed->Positions[Indices[InQuery.Triangle * 3 + Corner]]) * InQuery.Barycentric[Corner];
			Normal += FVector(Posed->Normals[Indices[InQuery.Triangle * 3 + Corner]]) * InQuery.Barycentric[Corner];
		}
		OutPoint.Normal = Normal.GetSafeNormal();
		return true;
	}
	return false;
}

bool FCharacterTattooBuilderCPUPicker::GetPosedTriangle(FName InSurface, int32 InTriangle, TStaticArray<FVector, 3>& OutCorners) const
{
	const TSharedPtr<const FCharacterTattooBuilderPosedSurface> Posed = Impl->Positions.GetLatest(InSurface);
	for (const TPair<FName, TSharedPtr<const UE::CharacterEditTools::Tattoo::Picking::FPickTopology>>& Surface : Impl->Surfaces)
	{
		if (Surface.Key != InSurface || !Posed || InTriangle < 0 || InTriangle >= Surface.Value->NumTriangles())
		{
			continue;
		}
		for (int32 Corner = 0; Corner < 3; ++Corner)
		{
			OutCorners[Corner] = Posed->Origin + FVector(Posed->Positions[Surface.Value->Indices[InTriangle * 3 + Corner]]);
		}
		return true;
	}
	return false;
}

uint64 FCharacterTattooBuilderCPUPicker::GetPoseKey() const
{
	return Impl->LastPoseKey;
}

FCharacterTattooBuilderPickTimings FCharacterTattooBuilderCPUPicker::GetLastTimings() const
{
	return Impl->Timings;
}

FCharacterTattooBuilderSurfaceHit FCharacterTattooBuilderCPUPicker::PickBruteForce(const FRay& InRay) const
{
	return Impl->Pick(InRay, /*bInBrute*/ true);
}

bool FCharacterTattooBuilderCPUPicker::IntersectTriangle(const FVector3d& InOrigin, const FVector3d& InDirection, const FVector3d& InA, const FVector3d& InB,
	const FVector3d& InC, double& OutDistance, FVector3d& OutBarycentric)
{
	// Prototype FTattooSurfaceGeometry::Pick (Möller–Trumbore, no back-face culling).
	const FVector3d E1 = InB - InA;
	const FVector3d E2 = InC - InA;
	const FVector3d P = FVector3d::CrossProduct(InDirection, E2);
	const double Det = FVector3d::DotProduct(E1, P);
	if (FMath::Abs(Det) < 1e-10)
	{
		return false;
	}
	const FVector3d T = InOrigin - InA;
	const double U = FVector3d::DotProduct(T, P) / Det;
	const FVector3d Q = FVector3d::CrossProduct(T, E1);
	const double V = FVector3d::DotProduct(InDirection, Q) / Det;
	if (U < 0.0 || V < 0.0 || U + V > 1.0)
	{
		return false;
	}
	const double Distance = FVector3d::DotProduct(E2, Q) / Det;
	if (!FMath::IsFinite(Distance) || Distance <= 1e-6)
	{
		return false;
	}
	OutDistance = Distance;
	OutBarycentric = FVector3d(1.0 - U - V, U, V);
	return true;
}
