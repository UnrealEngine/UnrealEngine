// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "UpdateConnector.h"

#include "ComponentTestSuite.debug_draw_validation_component.gen.h"
#include "ComponentTestSuite.stress_primitive_type.gen.h"

namespace verse
{

class transform_component;

class debug_draw_validation_component : public component
{
	DEBUG_DRAW_VALIDATION_COMPONENT_DEF();

public:
	virtual void OnAddedToSceneInternal() override;
	virtual void OnRemovingFromSceneInternal() override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	void UpdateVisualLogShapes(float DeltaTime);
	void DrawGridReplica(float DeltaTime, const FVector& InOrigin);
	void DrawStressPrimitives(const FVector& InOrigin);

	TWeakObjectPtr<transform_component> TransformComponent;
	FUpdateConnector UpdateConnector;

	// Primary toggle button
	TVal<bool> ToggleAllRows;

	// Group-level switches. Independent of ToggleAllRows; AND-ed with each per-row toggle so the VLog and helper paths can be exercised in isolation for A/B comparison.
	TVal<bool> EnableVLogRows;
	TVal<bool> EnableHelperRows;

	// UE_VLOG_* rows.
	TVal<bool> DrawVLogLocation;
	TVal<bool> DrawVLogSphere;
	TVal<bool> DrawVLogBox;
	TVal<bool> DrawVLogOBox;
	TVal<bool> DrawVLogCone;
	TVal<bool> DrawVLogCylinder;
	TVal<bool> DrawVLogCapsule;
	TVal<bool> DrawVLogSegment;
	TVal<bool> DrawVLogArrow;
	TVal<bool> DrawVLogCircle;
	TVal<bool> DrawVLogWireCircle;
	TVal<bool> DrawVLogPulledConvex;
	TVal<bool> DrawVLogMesh;
	TVal<bool> DrawVLogConvexPoly;
	TVal<bool> DrawVLogCoordinateSystem;
	TVal<bool> DrawVLogWorldText;

	// DrawDebug* helper rows. Exercise the DrawDebugHelpers.UseShaderPipeline fast path (UE::DebugDraw::*) vs the legacy ULineBatchComponent path.
	TVal<bool> DrawDebugLineHelper;
	TVal<bool> DrawDebugPointHelper;
	TVal<bool> DrawDebugSphereHelper;
	TVal<bool> DrawDebugBoxHelper;
	TVal<bool> DrawDebugCapsuleHelper;
	TVal<bool> DrawDebugCylinderHelper;
	TVal<bool> DrawDebugConeHelper;
	TVal<bool> DrawDebugArrowHelper;
	TVal<bool> DrawDebugCoordSystemHelper;
	TVal<bool> DrawDebugCrosshairsHelper;
	TVal<bool> DrawDebugSolidBoxHelper;
	TVal<bool> DrawDebugCircleHelper;
	TVal<bool> DrawDebugCameraHelper;
	TVal<bool> DrawDebugSolidBoxTransformHelper;
	TVal<bool> DrawDebugMeshHelper;
	TVal<bool> DrawDebugAltConeHelper;
	TVal<bool> DrawDebug2DDonutHelper;
	TVal<bool> DrawDebugCircleArcHelper;
	TVal<bool> DrawDebugSolidPlaneHelper;
	TVal<bool> DrawDebugArrowThickHelper;
	TVal<bool> DrawDebugEllipseHelper;
	TVal<bool> DrawDebug2DDonutEllipseHelper;
	TVal<bool> DrawDebugCircleArcDirHelper;

	//~ Stress / perf A/B knobs; pair with DrawDebugHelpers.UseShaderPipeline to A/B the LineBatcher vs UE::DebugDraw::* paths.

	/** StressMultiplier > 1 replicates the entire grid in +Z to scale draw volume linearly. */
	TVal<int64> StressMultiplier;

	/** Primitive type to stress test */
	TVal<Estress_primitive_type> StressPrimitiveType;

	/** Number of copies of 'StressPrimitiveType' to render within a cube of half-extent 'StressVolumeRadius' (positions sampled uniformly per axis via FRandRange). */
	TVal<int64> StressPrimitiveCount;

	/** Alpha for every stress primitive's color; below 255 routes through the WD-Translucent tier (per-view-family camera-sorted upload). */
	TVal<int64> StressPrimitiveAlpha;

	/** Radius of the sphere where to spawn the primitives */
	TVal<double> StressVolumeRadius;
};

} // verse
