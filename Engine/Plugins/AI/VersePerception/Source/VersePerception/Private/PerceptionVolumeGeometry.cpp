// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PerceptionVolumeGeometry.h"

#include "Engine/EngineTypes.h"
#include "MeshEntityComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "PhysicsEngine/PhysicsSettings.h"

namespace UE::VersePerception
{

bool FVolumeCollision::IsEmpty() const
{
	return Spheres.IsEmpty() && Boxes.IsEmpty() && Sphyls.IsEmpty() && TaperedCapsules.IsEmpty() && Convexes.IsEmpty();
}

void GatherQueryCollision(verse::mesh_component& Mesh, FVolumeCollision& OutCollision)
{
	const UBodySetup* BodySetup = Mesh.GetBodySetup();
	if (BodySetup == nullptr)
	{
		return;
	}

	// No simple shapes for complex-as-simple with triangle meshes.
	ECollisionTraceFlag TraceFlag = BodySetup->GetCollisionTraceFlag();
	if (TraceFlag == CTF_UseDefault)
	{
		TraceFlag = UPhysicsSettings::Get()->DefaultShapeComplexity;
	}
	if (TraceFlag == CTF_UseComplexAsSimple && !BodySetup->TriMeshGeometries.IsEmpty())
	{
		return;
	}

	const FKAggregateGeom& AggGeom = BodySetup->AggGeom;
	OutCollision.Spheres = AggGeom.SphereElems.FilterByPredicate([](const FKSphereElem& Elem) { return CollisionEnabledHasQuery(Elem.GetCollisionEnabled()); });
	OutCollision.Boxes = AggGeom.BoxElems.FilterByPredicate([](const FKBoxElem& Elem) { return CollisionEnabledHasQuery(Elem.GetCollisionEnabled()); });
	OutCollision.Sphyls = AggGeom.SphylElems.FilterByPredicate([](const FKSphylElem& Elem) { return CollisionEnabledHasQuery(Elem.GetCollisionEnabled()); });
	OutCollision.TaperedCapsules = AggGeom.TaperedCapsuleElems.FilterByPredicate([](const FKTaperedCapsuleElem& Elem) { return CollisionEnabledHasQuery(Elem.GetCollisionEnabled()); });
	for (const FKConvexElem& Elem : AggGeom.ConvexElems)
	{
		if (CollisionEnabledHasQuery(Elem.GetCollisionEnabled()) && Elem.GetChaosConvexMesh().IsValid())
		{
			OutCollision.Convexes.Add(Elem.GetChaosConvexMesh());
		}
	}
}

bool GatherConvexEdges(const Chaos::FConvex& Convex, TArray<TPair<FVector, FVector>>& OutEdges)
{
	if (!Convex.HasStructureData())
	{
		return false;
	}

	TSet<TPair<int32, int32>> SeenEdges;
	for (int32 Plane = 0; Plane < Convex.NumPlanes(); ++Plane)
	{
		const int32 NumFaceVertices = Convex.NumPlaneVertices(Plane);
		for (int32 Corner = 0; Corner < NumFaceVertices; ++Corner)
		{
			const int32 A = Convex.GetPlaneVertex(Plane, Corner);
			const int32 B = Convex.GetPlaneVertex(Plane, (Corner + 1) % NumFaceVertices);
			bool bAlreadySeen = false;
			SeenEdges.Add(TPair<int32, int32>(FMath::Min(A, B), FMath::Max(A, B)), &bAlreadySeen);
			if (A != B && !bAlreadySeen)
			{
				OutEdges.Emplace(FVector(Convex.GetVertex(A)), FVector(Convex.GetVertex(B)));
			}
		}
	}
	return true;
}

}
