// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULE/Reduce.h"

#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Pipeline/Pipeline.h"
#include "JOULECore/Internal/JOULE/Core/RunFrame.h"
#include "JOULE/Core/JouleConfig.h"
#include "JOULE/Optimizer.h"
#include "HAL/Platform.h"
#include "HAL/PlatformTime.h"
#include "Math/Vector.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

JOULE::FJOULEReduceOutcome JOULE::JOULEReduceOnly(const FJOULEMesh& InputMesh, const FJOULEConfig& Config)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(JOULE::ReduceOnly);

	FJOULEReduceOutcome Outcome;

	if (InputMesh.Vertices.Num() == 0 || InputMesh.Indices.Num() < 3)
	{
		Outcome.Status = EOptimizeStatus::EmptyInput;
		Outcome.Error = TEXT("reduce: empty input mesh");
		return Outcome;
	}

	const FBuildContext Ctx(Config);

	FJOULEMesh NormalizedMesh = InputMesh;
	const FRunFrame Frame = FRunFrame::Normalize(NormalizedMesh);

	FMesh Mesh;
	if (ToInternalMesh(NormalizedMesh, Mesh) != EMeshFeatures::Ok)
	{
		Outcome.Status = EOptimizeStatus::DegenerateInput;
		Outcome.Error = TEXT("reduce: degenerate rest triangle in the input");
		return Outcome;
	}

	const double StartSeconds = FPlatformTime::Seconds();
	RepairAndReduce(Ctx, Mesh);
	Outcome.WallSeconds = FPlatformTime::Seconds() - StartSeconds;

	// Back to the input's frame
	const int32 NumVerts = Mesh.NumVerts();
	const int32 NumTris = Mesh.NumFaces();

	Outcome.Reduced.Vertices.Reserve(NumVerts);
	for (int32 Vert = 0; Vert < NumVerts; ++Vert)
	{
		Outcome.Reduced.Vertices.Add(Frame.FromUnit(FVector3d(Mesh.VRest(Vert, 0), Mesh.VRest(Vert, 1), Mesh.VRest(Vert, 2))));
	}

	Outcome.Reduced.Indices.Reserve(3 * NumTris);
	for (int32 Tri = 0; Tri < NumTris; ++Tri)
	{
		Outcome.Reduced.Indices.Add(Mesh.F(Tri, 0));
		Outcome.Reduced.Indices.Add(Mesh.F(Tri, 1));
		Outcome.Reduced.Indices.Add(Mesh.F(Tri, 2));
	}

	return Outcome;
}
