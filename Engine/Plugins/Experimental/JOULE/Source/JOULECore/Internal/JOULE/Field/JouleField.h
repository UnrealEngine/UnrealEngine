// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "JOULECore/Internal/JOULE/Core/MathTypes.h"
#include "JOULECore/Internal/JOULE/Field/JouleCache.h"
#include "HAL/Platform.h"

#include <vector>

namespace JOULE
{
	struct FBuildContext;
	struct FChart;
	struct FVizSink;

	double EnergyValue(const FBuildContext& Ctx, FChart& Chart, const MatX& V);

	double Distortion(const FBuildContext& Ctx, FChart& Chart, const MatX& V);

	VecX JouleResidualPerElem(const FBuildContext& Ctx, FChart& Chart, const MatX& V);

	/** The carried field in master space, anchored to V on first use */
	MatX FieldCornerUv(const FBuildContext& Ctx, FChart& Chart, const MatX& V);

	MatX FieldCornerUvSlots(const FBuildContext& Ctx, FChart& Chart, const MatX& V);

	/** Fit the field to the map: the least-squares U the trilinear reconstruction reproduces V with */
	void AnchorUstate(const FBuildContext& Ctx, FChart& Chart, const MatX& V);

	FFieldCarry SnapshotFieldCarry(const FChart& Chart);

	/** Seeds UState on the refined lattice from the carried field; returns the masters it could not source, which a partial carry leaves at zero */
	int32 ProlongFieldState(const FBuildContext& Ctx, FChart& Chart, const FFieldCarry& Carry, bool bAcceptPartial = false);

	void FieldStencil(const FBuildContext& Ctx, FChart& Chart, std::vector<int32>& OutDof, std::vector<float>& OutW, int32& OutNumDof);

	void EmitFieldConn(FVizSink* Rec, int32 Topo, const FBuildContext& Ctx, FChart& Chart);

	FJouleOperator JouleOperator(const FBuildContext& Ctx, FChart& Chart);
}
