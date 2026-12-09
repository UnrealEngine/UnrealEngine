// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "JOULECore/Internal/JOULE/Solve/CommitGate.h"
#include "JOULECore/Internal/JOULE/Field/Chart.h"
#include "JOULECore/Internal/JOULE/Mesh/Mesh.h"
#include "JOULECore/Internal/JOULE/Mesh/MeshQueries.h"
#include "JOULECore/Internal/JOULE/Solve/AirMesh.h"
#include "JOULE/Core/JouleConfig.h"

#include <optional>

JOULE::FCommitVerdict JOULE::EvaluateCommit(const FBuildContext& Ctx, const FChart& Chart, const std::optional<FMesh>& Air,
                                            double V0, double Empty0, double VNew, double PackNew, double PackW, double Thres)
{
	const FMesh& Mesh = Chart.Mesh;

	FCommitVerdict Verdict;
	Verdict.bAirOk = !Air || AirInjective(*Air);
	Verdict.bValid = Mesh.CheckInversion() && Verdict.bAirOk && IsPlanarChart(Mesh);

	const double PackCounted = (Verdict.bValid && PackW > 0.0) ? PackNew : 0.0;
	Verdict.Gate = (VNew + PackW * PackCounted) - (V0 + PackW * Empty0);
	Verdict.bAccept = Verdict.bValid && Verdict.Gate < -Thres;

	return Verdict;
}
