// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DebugDrawValidationComponent.h"

#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "Entity.h"
#include "ExecutionManager.h"
#include "Math/RandomStream.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "TransformEntityComponent.h"
#include "VisualLogger/VisualLogger.h"
#include "VerseVM/VVMNames.h"

#include "ComponentTestSuite.debug_draw_validation_component.gen.ipp"
#include "ComponentTestSuite.stress_primitive_type.gen.ipp"

DEFINE_LOG_CATEGORY_STATIC(LogDebugDrawValidation, Log, All);

namespace verse
{

	DEBUG_DRAW_VALIDATION_COMPONENT_IMPL()

	namespace debug_draw_validation
	{
		constexpr double CellSize = 400.0;

		// Two alpha values are used per row to demonstrate the alpha = opaque vs alpha = half cases.
		constexpr uint8 OpaqueAlpha = 255;
		constexpr uint8 HalfAlpha = 128;

		// Three thickness values used by the rows that emit a "thin / thick / extra thick" set
		// (UE_VLOG_LOCATION, UE_VLOG_SEGMENT_THICK, UE_VLOG_*CIRCLE_THICK, UE_VLOG_COORDINATESYSTEM).
		constexpr int32 ThinThickness = 1;
		constexpr int32 ThickThickness = 5;
		constexpr int32 ExtraThickThickness = 10;

		// Half-extent used by the +/-X (or +/-Z) layouts inside a single grid cell. Cells are
		// CellSize across; the layout half-extent is intentionally well below CellSize so adjacent
		// columns do not visually overlap.
		constexpr double CellLayoutHalfExtent = 100.0;

		// Named constants.
		constexpr bool bNotPersistent = false;
		constexpr float NoLifeTime = 0.f;
		constexpr float HairlineThickness = 0.f;

		// Shared shape parameters reused across multiple rows.
		constexpr int32 SphereSegments = 12;
		constexpr int32 ConeSides = 12;
		constexpr int32 CylinderSegments = 12;
		constexpr int32 CircleSegments = 32;
		constexpr float SphereRadius = 100.0f;
		constexpr float ConeLength = 150.0f;
		constexpr float ConeAngle = FMath::DegreesToRadians(25.0f);
		constexpr float CapsuleHalfHeight = 100.0f;
		constexpr float CapsuleRadius = 50.0f;
		constexpr float CylinderRadius = 75.0f;
		constexpr float CircleRadius = 100.0f;
		const FVector BoxExtent(100.0, 100.0, 100.0);

		static FVector CellCenter(const FVector& Origin, const int32 Row, const int32 Col)
		{
			return Origin + FVector(static_cast<double>(Col) * CellSize, static_cast<double>(Row) * CellSize, 0.0);
		}

		// Palette deliberately mixes pure primaries (0/255-only channels - round-trip identically through sRGB <-> linear)
		// with mid-value and asymmetric mid-value entries that DO exercise the sRGB encoding curve. The mid entries are
		// the ones that surface FColor -> shader-pipeline color mismatches (see PackColorR8G8B8A8 in DebugDrawModule.cpp);
		// without them only one row would be visibly affected by a regression and the bug could hide. Sized to 16 so each
		// of the 16 VLog rows (RowIndex 0-15) gets a unique color; helpers stacked at +Z over those rows share the row's
		// color for column-by-column parity. Standalone helper rows (RowIndex >= 16) wrap modulo and reuse VLog palette
		// colors - acceptable because they sit in separate grid cells with no VLog reference to color-compare against.
		static FColor RowColor(const int32 Row, const uint8 Alpha)
		{
			static constexpr FColor Palette[] = {
				// Pure primaries / secondaries - 0/255-only channels; round-trip identically.
				FColor(255,   0,   0),  // 0  red
				FColor(  0, 255,   0),  // 1  green
				FColor(  0,   0, 255),  // 2  blue
				FColor(255, 255,   0),  // 3  yellow
				FColor(255,   0, 255),  // 4  magenta
				FColor(  0, 255, 255),  // 5  cyan
				FColor(255, 255, 255),  // 6  white

				// Single mid-channel - smallest case that exercises sRGB conversion (the original orange).
				FColor(255, 128,   0),  // 7  orange

				// All-equal mid values - exposes gray-axis sRGB curve.
				FColor(128, 128, 128),  // 8  mid gray
				FColor( 64,  64,  64),  // 9  dark gray (low end of sRGB curve, near linear region)
				FColor(200, 200, 200),  // 10 light gray (high end of sRGB curve)

				// Asymmetric mid values - each channel hits a different point on the sRGB curve.
				FColor( 64, 128, 192),  // 11 cool gradient (low/mid/high)
				FColor(192, 128,  64),  // 12 warm gradient (mirror of 11)
				FColor(255, 192,  32),  // 13 gold (high/mid-high/low-mid)
				FColor( 96, 192,  96),  // 14 desaturated green (low-mid green emphasized)
				FColor(200,  64, 160),  // 15 magenta-pink (asymmetric near magenta primary)
			};
			constexpr int32 PaletteNum = UE_ARRAY_COUNT(Palette);
			FColor Color = Palette[((Row % PaletteNum) + PaletteNum) % PaletteNum];
			Color.A = Alpha;
			return Color;
		}

	} // debug_draw_validation

	void debug_draw_validation_component::OnAddedToSceneInternal()
	{
		Super::OnAddedToSceneInternal();

		TransformComponent = UE::SceneGraphAPI::GetOrCreateComponentByType<transform_component>(Entity);

		if (!UpdateConnector.IsConnected())
		{
			UpdateConnector = FExecutionManager::Get().RegisterObject(this, &ThisClass::UpdateVisualLogShapes, FUpdateDependencies());
		}
	}

	void debug_draw_validation_component::OnRemovingFromSceneInternal()
	{
		if (UpdateConnector.IsConnected())
		{
			FExecutionManager::Get().Unregister(UpdateConnector);
		}
		TransformComponent.Reset();

		Super::OnRemovingFromSceneInternal();
	}

#if WITH_EDITOR
	void debug_draw_validation_component::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
	{
		Super::PostEditChangeProperty(PropertyChangedEvent);

		if (PropertyChangedEvent.Property == nullptr)
		{
			return;
		}

		const FString PropertyName = Verse::Names::Private::UnmangleCasedName(PropertyChangedEvent.GetPropertyName());
		if (PropertyName != GET_MEMBER_NAME_STRING_VIEW_CHECKED(debug_draw_validation_component, ToggleAllRows))
		{
			return;
		}

		if (!ToggleAllRows.Get())
		{
			// Only act when the user ticks the button; ignore our own reset-to-false below.
			return;
		}

		const bool bAnyEnabled =
			DrawVLogLocation.Get() || DrawVLogSphere.Get() || DrawVLogBox.Get() ||
			DrawVLogOBox.Get() || DrawVLogCone.Get() || DrawVLogCylinder.Get() ||
			DrawVLogCapsule.Get() || DrawVLogSegment.Get() || DrawVLogArrow.Get() ||
			DrawVLogCircle.Get() || DrawVLogWireCircle.Get() || DrawVLogPulledConvex.Get() ||
			DrawVLogMesh.Get() || DrawVLogConvexPoly.Get() || DrawVLogCoordinateSystem.Get() ||
			DrawVLogWorldText.Get() || DrawDebugLineHelper.Get() || DrawDebugPointHelper.Get() ||
			DrawDebugSphereHelper.Get() || DrawDebugBoxHelper.Get() || DrawDebugCapsuleHelper.Get() ||
			DrawDebugCylinderHelper.Get() || DrawDebugConeHelper.Get() || DrawDebugArrowHelper.Get() ||
			DrawDebugCoordSystemHelper.Get() || DrawDebugCrosshairsHelper.Get() || DrawDebugSolidBoxHelper.Get() ||
			DrawDebugCircleHelper.Get() || DrawDebugCameraHelper.Get() || DrawDebugSolidBoxTransformHelper.Get() ||
			DrawDebugMeshHelper.Get() || DrawDebugAltConeHelper.Get() || DrawDebug2DDonutHelper.Get() ||
			DrawDebugCircleArcHelper.Get() || DrawDebugSolidPlaneHelper.Get() ||
			DrawDebugArrowThickHelper.Get() || DrawDebugEllipseHelper.Get() ||
			DrawDebug2DDonutEllipseHelper.Get() || DrawDebugCircleArcDirHelper.Get();
		const bool bNewValue = !bAnyEnabled;

		DrawVLogLocation.Init(bNewValue, this);
		DrawVLogSphere.Init(bNewValue, this);
		DrawVLogBox.Init(bNewValue, this);
		DrawVLogOBox.Init(bNewValue, this);
		DrawVLogCone.Init(bNewValue, this);
		DrawVLogCylinder.Init(bNewValue, this);
		DrawVLogCapsule.Init(bNewValue, this);
		DrawVLogSegment.Init(bNewValue, this);
		DrawVLogArrow.Init(bNewValue, this);
		DrawVLogCircle.Init(bNewValue, this);
		DrawVLogWireCircle.Init(bNewValue, this);
		DrawVLogPulledConvex.Init(bNewValue, this);
		DrawVLogMesh.Init(bNewValue, this);
		DrawVLogConvexPoly.Init(bNewValue, this);
		DrawVLogCoordinateSystem.Init(bNewValue, this);
		DrawVLogWorldText.Init(bNewValue, this);

		DrawDebugLineHelper.Init(bNewValue, this);
		DrawDebugPointHelper.Init(bNewValue, this);
		DrawDebugSphereHelper.Init(bNewValue, this);
		DrawDebugBoxHelper.Init(bNewValue, this);
		DrawDebugCapsuleHelper.Init(bNewValue, this);
		DrawDebugCylinderHelper.Init(bNewValue, this);
		DrawDebugConeHelper.Init(bNewValue, this);
		DrawDebugArrowHelper.Init(bNewValue, this);
		DrawDebugCoordSystemHelper.Init(bNewValue, this);
		DrawDebugCrosshairsHelper.Init(bNewValue, this);
		DrawDebugSolidBoxHelper.Init(bNewValue, this);
		DrawDebugCircleHelper.Init(bNewValue, this);
		DrawDebugCameraHelper.Init(bNewValue, this);
		DrawDebugSolidBoxTransformHelper.Init(bNewValue, this);
		DrawDebugMeshHelper.Init(bNewValue, this);
		DrawDebugAltConeHelper.Init(bNewValue, this);
		DrawDebug2DDonutHelper.Init(bNewValue, this);
		DrawDebugCircleArcHelper.Init(bNewValue, this);
		DrawDebugSolidPlaneHelper.Init(bNewValue, this);
		DrawDebugArrowThickHelper.Init(bNewValue, this);
		DrawDebugEllipseHelper.Init(bNewValue, this);
		DrawDebug2DDonutEllipseHelper.Init(bNewValue, this);
		DrawDebugCircleArcDirHelper.Init(bNewValue, this);

		// Reset the button so the user can click it again.
		ToggleAllRows.Init(false, this);
	}
#endif // WITH_EDITOR

	void debug_draw_validation_component::UpdateVisualLogShapes(float DeltaTime)
	{
		if (!TransformComponent.IsValid())
		{
			return;
		}

		const FTransform EntityTransform = TransformComponent->GetGlobalFTransform();
		const FVector EntityOrigin = EntityTransform.GetLocation();

		// Replicate the entire grid in +Z so the per-frame draw count scales linearly. Spacing exceeds DrawDebugHelperZOffset (400 cm) + the tallest shape extent (~150 cm for the cone / capsule rows) so replicas do not visually overlap.
		const int32 StressMultiplierValue = FMath::Max<int32>(1, static_cast<int32>(StressMultiplier.Get()));
		constexpr double StressReplicaZSpacing = 1500.0;
		for (int32 ReplicaIndex = 0; ReplicaIndex < StressMultiplierValue; ++ReplicaIndex)
		{
			const FVector ReplicaOrigin = EntityOrigin + FVector(0.0, 0.0, static_cast<double>(ReplicaIndex) * StressReplicaZSpacing);
			DrawGridReplica(DeltaTime, ReplicaOrigin);
		}

		DrawStressPrimitives(EntityOrigin);
	}

	void debug_draw_validation_component::DrawGridReplica(float DeltaTime, const FVector& InOrigin)
	{
		using namespace debug_draw_validation;
		const FVector Origin = InOrigin;
		const bool bDrawVLogs = EnableVLogRows.Get();
		const bool bDrawHelpers = EnableHelperRows.Get();

		if (bDrawVLogs)
		{
			// RowIndex advances once per row regardless of whether that row's toggle is enabled, so
			// each shape macro keeps its fixed grid Y position. RowColor(RowIndex, _) wraps inside
			// the palette via modulo, so column hue cycles every PaletteNum rows.
			int32 RowIndex = 0;

			// Row: UE_VLOG_LOCATION - thin/thick thickness, opaque/half alpha.
			if (DrawVLogLocation.Get())
			{
				UE_VLOG_LOCATION(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 0), ThinThickness, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_LOCATION(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 1), ThinThickness, RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_LOCATION(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 2), ThickThickness, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_LOCATION(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 3), ThickThickness, RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_SPHERE / UE_VLOG_WIRESPHERE
			if (DrawVLogSphere.Get())
			{
				UE_VLOG_SPHERE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 0), SphereRadius, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_SPHERE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 1), SphereRadius, RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_WIRESPHERE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 2), SphereRadius, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_WIRESPHERE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 3), SphereRadius, RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_BOX / UE_VLOG_WIREBOX
			if (DrawVLogBox.Get())
			{
				auto MakeAABB = [&](const int32 Col)
					{
						const FVector C = CellCenter(Origin, RowIndex, Col);
						return FBox(C - BoxExtent, C + BoxExtent);
					};
				UE_VLOG_BOX(this, LogDebugDrawValidation, Log, MakeAABB(0), RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_BOX(this, LogDebugDrawValidation, Log, MakeAABB(1), RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_WIREBOX(this, LogDebugDrawValidation, Log, MakeAABB(2), RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_WIREBOX(this, LogDebugDrawValidation, Log, MakeAABB(3), RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_OBOX / UE_VLOG_WIREOBOX (rotated about +Z so the box-axis difference vs the AABB row above is visible)
			if (DrawVLogOBox.Get())
			{
				constexpr double OBoxYawDegrees = 30.0;
				const FVector OBoxExtent(100.0, 100.0, 100.0);
				const FBox LocalOBox(-OBoxExtent, OBoxExtent);
				const FQuat OBoxRot(FVector::UpVector, FMath::DegreesToRadians(OBoxYawDegrees));
				auto MakeOBoxMatrix = [&](const int32 Col)
					{
						return FTransform(OBoxRot, CellCenter(Origin, RowIndex, Col), FVector::OneVector).ToMatrixNoScale();
					};
				UE_VLOG_OBOX(this, LogDebugDrawValidation, Log, LocalOBox, MakeOBoxMatrix(0), RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_OBOX(this, LogDebugDrawValidation, Log, LocalOBox, MakeOBoxMatrix(1), RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_WIREOBOX(this, LogDebugDrawValidation, Log, LocalOBox, MakeOBoxMatrix(2), RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_WIREOBOX(this, LogDebugDrawValidation, Log, LocalOBox, MakeOBoxMatrix(3), RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_CONE / UE_VLOG_WIRECONE (apex at cell center, axis along +Z)
			if (DrawVLogCone.Get())
			{
				const FVector ConeDir = FVector::UpVector;
				UE_VLOG_CONE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 0), ConeDir, ConeLength, ConeAngle, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_CONE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 1), ConeDir, ConeLength, ConeAngle, RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_WIRECONE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 2), ConeDir, ConeLength, ConeAngle, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_WIRECONE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 3), ConeDir, ConeLength, ConeAngle, RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_CYLINDER / UE_VLOG_WIRECYLINDER (axis vertical, +/-CellLayoutHalfExtent about cell center)
			if (DrawVLogCylinder.Get())
			{
				auto CylStart = [&](const int32 Col) { return CellCenter(Origin, RowIndex, Col) + FVector(0.0, 0.0, -CellLayoutHalfExtent); };
				auto CylEnd = [&](const int32 Col) { return CellCenter(Origin, RowIndex, Col) + FVector(0.0, 0.0, CellLayoutHalfExtent); };
				UE_VLOG_CYLINDER(this, LogDebugDrawValidation, Log, CylStart(0), CylEnd(0), CylinderRadius, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_CYLINDER(this, LogDebugDrawValidation, Log, CylStart(1), CylEnd(1), CylinderRadius, RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_WIRECYLINDER(this, LogDebugDrawValidation, Log, CylStart(2), CylEnd(2), CylinderRadius, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_WIRECYLINDER(this, LogDebugDrawValidation, Log, CylStart(3), CylEnd(3), CylinderRadius, RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_CAPSULE / UE_VLOG_WIRECAPSULE
			if (DrawVLogCapsule.Get())
			{
				UE_VLOG_CAPSULE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 0), CapsuleHalfHeight, CapsuleRadius, FQuat::Identity, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_CAPSULE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 1), CapsuleHalfHeight, CapsuleRadius, FQuat::Identity, RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_WIRECAPSULE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 2), CapsuleHalfHeight, CapsuleRadius, FQuat::Identity, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_WIRECAPSULE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 3), CapsuleHalfHeight, CapsuleRadius, FQuat::Identity, RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_SEGMENT (default thickness) / UE_VLOG_SEGMENT_THICK (extra-thick)
			if (DrawVLogSegment.Get())
			{
				auto SegStart = [&](const int32 Col) { return CellCenter(Origin, RowIndex, Col) + FVector(-CellLayoutHalfExtent, 0.0, 0.0); };
				auto SegEnd = [&](const int32 Col) { return CellCenter(Origin, RowIndex, Col) + FVector(CellLayoutHalfExtent, 0.0, 0.0); };
				UE_VLOG_SEGMENT(this, LogDebugDrawValidation, Log, SegStart(0), SegEnd(0), RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_SEGMENT(this, LogDebugDrawValidation, Log, SegStart(1), SegEnd(1), RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_SEGMENT_THICK(this, LogDebugDrawValidation, Log, SegStart(2), SegEnd(2), RowColor(RowIndex, OpaqueAlpha), ExtraThickThickness, TEXT(""));
				UE_VLOG_SEGMENT_THICK(this, LogDebugDrawValidation, Log, SegStart(3), SegEnd(3), RowColor(RowIndex, HalfAlpha), ExtraThickThickness, TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_ARROW (default magnitude) / UE_VLOG_ARROW_MAG (custom magnitude)
			if (DrawVLogArrow.Get())
			{
				constexpr uint16 CustomArrowMag = 4;
				auto ArrowStart = [&](const int32 Col) { return CellCenter(Origin, RowIndex, Col) + FVector(-CellLayoutHalfExtent, 0.0, 0.0); };
				auto ArrowEnd = [&](const int32 Col) { return CellCenter(Origin, RowIndex, Col) + FVector(CellLayoutHalfExtent, 0.0, 0.0); };
				UE_VLOG_ARROW(this, LogDebugDrawValidation, Log, ArrowStart(0), ArrowEnd(0), RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_ARROW(this, LogDebugDrawValidation, Log, ArrowStart(1), ArrowEnd(1), RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_ARROW_MAG(this, LogDebugDrawValidation, Log, ArrowStart(2), ArrowEnd(2), RowColor(RowIndex, OpaqueAlpha), CustomArrowMag, TEXT(""));
				UE_VLOG_ARROW_MAG(this, LogDebugDrawValidation, Log, ArrowStart(3), ArrowEnd(3), RowColor(RowIndex, HalfAlpha), CustomArrowMag, TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_CIRCLE (solid, default thickness vs ExtraThickThickness)
			if (DrawVLogCircle.Get())
			{
				const FVector CircleUp = FVector::UpVector;
				UE_VLOG_CIRCLE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 0), CircleUp, CircleRadius, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_CIRCLE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 1), CircleUp, CircleRadius, RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_CIRCLE_THICK(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 2), CircleUp, CircleRadius, RowColor(RowIndex, OpaqueAlpha), ExtraThickThickness, TEXT(""));
				UE_VLOG_CIRCLE_THICK(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 3), CircleUp, CircleRadius, RowColor(RowIndex, HalfAlpha), ExtraThickThickness, TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_WIRECIRCLE (wire, default thickness vs ExtraThickThickness)
			if (DrawVLogWireCircle.Get())
			{
				const FVector CircleUp = FVector::UpVector;
				UE_VLOG_WIRECIRCLE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 0), CircleUp, CircleRadius, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_WIRECIRCLE(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 1), CircleUp, CircleRadius, RowColor(RowIndex, HalfAlpha), TEXT(""));
				UE_VLOG_WIRECIRCLE_THICK(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 2), CircleUp, CircleRadius, RowColor(RowIndex, OpaqueAlpha), ExtraThickThickness, TEXT(""));
				UE_VLOG_WIRECIRCLE_THICK(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 3), CircleUp, CircleRadius, RowColor(RowIndex, HalfAlpha), ExtraThickThickness, TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_PULLEDCONVEX (2D quad extruded vertically by +/-PulledConvexHalfHeight)
			if (DrawVLogPulledConvex.Get())
			{
				constexpr double PulledConvexHalfHeight = 50.0;
				auto MakeQuadPoints = [&](const int32 Col) -> TArray<FVector>
					{
						const FVector C = CellCenter(Origin, RowIndex, Col);
						return {
							C + FVector(-CellLayoutHalfExtent, -CellLayoutHalfExtent, 0.0),
							C + FVector(CellLayoutHalfExtent, -CellLayoutHalfExtent, 0.0),
							C + FVector(CellLayoutHalfExtent, CellLayoutHalfExtent, 0.0),
							C + FVector(-CellLayoutHalfExtent, CellLayoutHalfExtent, 0.0),
						};
					};
				TArray<FVector> PulledQuad0 = MakeQuadPoints(0);
				TArray<FVector> PulledQuad1 = MakeQuadPoints(1);
				UE_VLOG_PULLEDCONVEX(this, LogDebugDrawValidation, Log, PulledQuad0, Origin.Z - PulledConvexHalfHeight, Origin.Z + PulledConvexHalfHeight, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_PULLEDCONVEX(this, LogDebugDrawValidation, Log, PulledQuad1, Origin.Z - PulledConvexHalfHeight, Origin.Z + PulledConvexHalfHeight, RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_MESH (tetrahedron: 4 verts, 4 triangles)
			if (DrawVLogMesh.Get())
			{
				auto MakeVertices = [&](const int32 Col) -> TArray<FVector>
					{
						const FVector C = CellCenter(Origin, RowIndex, Col);
						return {
							C + FVector(-75.0, -50.0, -50.0),
							C + FVector(75.0, -50.0, -50.0),
							C + FVector(0.0, 75.0, -50.0),
							C + FVector(0.0, 0.0, 100.0),
						};
					};
				const TArray<int32> Indices =
				{
					0, 1, 2,
					0, 2, 3,
					0, 3, 1,
					1, 3, 2,
				};
				TArray<FVector> Vertices0 = MakeVertices(0);
				TArray<FVector> Vertices1 = MakeVertices(1);
				UE_VLOG_MESH(this, LogDebugDrawValidation, Log, Vertices0, Indices, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_MESH(this, LogDebugDrawValidation, Log, Vertices1, Indices, RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_CONVEXPOLY (pentagon in XY plane)
			if (DrawVLogConvexPoly.Get())
			{
				constexpr int32 PentagonSides = 5;
				constexpr float PentagonRadius = 100.0f;
				auto MakePentagon = [&](const int32 Col) -> TArray<FVector>
					{
						const FVector C = CellCenter(Origin, RowIndex, Col);
						TArray<FVector> Points;
						Points.Reserve(PentagonSides);
						for (int32 Index = 0; Index < PentagonSides; ++Index)
						{
							const float Angle = static_cast<float>(Index) * 2.0f * PI / static_cast<float>(PentagonSides);
							Points.Add(C + FVector(FMath::Cos(Angle) * PentagonRadius, FMath::Sin(Angle) * PentagonRadius, 0.0f));
						}
						return Points;
					};
				TArray<FVector> Pentagon0 = MakePentagon(0);
				TArray<FVector> Pentagon1 = MakePentagon(1);
				UE_VLOG_CONVEXPOLY(this, LogDebugDrawValidation, Log, Pentagon0, RowColor(RowIndex, OpaqueAlpha), TEXT(""));
				UE_VLOG_CONVEXPOLY(this, LogDebugDrawValidation, Log, Pentagon1, RowColor(RowIndex, HalfAlpha), TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_COORDINATESYSTEM (thin vs thick axis lines, opaque vs half alpha)
			if (DrawVLogCoordinateSystem.Get())
			{
				const FRotator Rotator = FRotator::ZeroRotator;
				constexpr float Scale = 100.0f;
				UE_VLOG_COORDINATESYSTEM(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 0), Rotator, Scale, RowColor(RowIndex, OpaqueAlpha), ThinThickness, TEXT(""));
				UE_VLOG_COORDINATESYSTEM(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 1), Rotator, Scale, RowColor(RowIndex, HalfAlpha), ThinThickness, TEXT(""));
				UE_VLOG_COORDINATESYSTEM(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 2), Rotator, Scale, RowColor(RowIndex, OpaqueAlpha), ThickThickness, TEXT(""));
				UE_VLOG_COORDINATESYSTEM(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 3), Rotator, Scale, RowColor(RowIndex, HalfAlpha), ThickThickness, TEXT(""));
			}
			++RowIndex;

			// Row: UE_VLOG_WORLDTEXT (world-anchored label-only text). Exercises the four-corner alpha/format permutations without any carrier geometry,
			// so a missing label means the row is invisible (label suppressed by per-category gate).
			if (DrawVLogWorldText.Get())
			{
				UE_VLOG_WORLDTEXT(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 0), RowColor(RowIndex, OpaqueAlpha), TEXT("row=%d col=%d alpha=%d"), RowIndex, 0, OpaqueAlpha);
				UE_VLOG_WORLDTEXT(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 1), RowColor(RowIndex, HalfAlpha), TEXT("row=%d col=%d alpha=%d"), RowIndex, 1, HalfAlpha);
				UE_VLOG_WORLDTEXT(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 2), RowColor(RowIndex, OpaqueAlpha), TEXT("row=%d col=%d alpha=%d"), RowIndex, 2, OpaqueAlpha);
				UE_VLOG_WORLDTEXT(this, LogDebugDrawValidation, Log, CellCenter(Origin, RowIndex, 3), RowColor(RowIndex, HalfAlpha), TEXT("row=%d col=%d alpha=%d"), RowIndex, 3, HalfAlpha);
			}
			++RowIndex;

		}  // if (bDrawVLogs)

		if (bDrawHelpers)
		{
			// DrawDebug* helper rows stack above their matching UE_VLOG_* row at the same X / Y, offset by DrawDebugHelperZOffset in +Z.
			// Each row reuses the matching VLog row's palette index so the colors line up and the only visible difference is the rendering path
			// (ULineBatchComponent pre-PP by default; UE::DebugDraw::* post-PP when DrawDebugHelpers.UseShaderPipeline is on).
			// 400 cm leaves a comfortable gap: the tallest VLog shapes (cone, capsule) extend +/-150 cm and the DrawDebug shapes match, so adjacent stacks won't overlap.
			constexpr double DrawDebugHelperZOffset = 400.0;
			const FVector DrawDebugHelperZ(0.0, 0.0, DrawDebugHelperZOffset);

			// Stacks above the UE_VLOG_SEGMENT row; same Start -> End layout, same colors / thicknesses.
			constexpr int32 DrawDebugLineMatchRow = 7;
			if (DrawDebugLineHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					auto LineStart = [&](const int32 Col) { return CellCenter(Origin, DrawDebugLineMatchRow, Col) + FVector(-CellLayoutHalfExtent, 0.0, 0.0) + DrawDebugHelperZ; };
					auto LineEnd = [&](const int32 Col) { return CellCenter(Origin, DrawDebugLineMatchRow, Col) + FVector(CellLayoutHalfExtent, 0.0, 0.0) + DrawDebugHelperZ; };
					DrawDebugLine(World, LineStart(0), LineEnd(0), RowColor(DrawDebugLineMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugLine(World, LineStart(1), LineEnd(1), RowColor(DrawDebugLineMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugLine(World, LineStart(2), LineEnd(2), RowColor(DrawDebugLineMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ExtraThickThickness));
					DrawDebugLine(World, LineStart(3), LineEnd(3), RowColor(DrawDebugLineMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ExtraThickThickness));
				}
			}

			// Stacks above the UE_VLOG_LOCATION row.
			// UE_VLOG_LOCATION's Thickness argument is IGNORED by the renderer; both the immediate-render sink and the replay renderer force UE::DebugDraw::Point
			// with a hardcoded 16-unit arm length (see VLogImmediateRenderSink and FVisualLogEntryRenderer's SinglePoint case).
			// So all four columns of the VLog Location row look identical regardless of the thin/thick thickness arg.
			// Match that here: use the same hardcoded 16-unit Size for every column.
			// The thin/thick columns differ only in alpha (opaque/half), matching the VLog row's effective output.
			constexpr int32 DrawDebugPointMatchRow = 0;
			if (DrawDebugPointHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					constexpr float VLogSinglePointSize = 16.0f;
					DrawDebugPoint(World, CellCenter(Origin, DrawDebugPointMatchRow, 0) + DrawDebugHelperZ, VLogSinglePointSize, RowColor(DrawDebugPointMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugPoint(World, CellCenter(Origin, DrawDebugPointMatchRow, 1) + DrawDebugHelperZ, VLogSinglePointSize, RowColor(DrawDebugPointMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugPoint(World, CellCenter(Origin, DrawDebugPointMatchRow, 2) + DrawDebugHelperZ, VLogSinglePointSize, RowColor(DrawDebugPointMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugPoint(World, CellCenter(Origin, DrawDebugPointMatchRow, 3) + DrawDebugHelperZ, VLogSinglePointSize, RowColor(DrawDebugPointMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World);
				}
			}

			// Stacks above the UE_VLOG_SPHERE row.
			constexpr int32 DrawDebugSphereMatchRow = 1;
			if (DrawDebugSphereHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					DrawDebugSphere(World, CellCenter(Origin, DrawDebugSphereMatchRow, 0) + DrawDebugHelperZ, SphereRadius, SphereSegments, RowColor(DrawDebugSphereMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugSphere(World, CellCenter(Origin, DrawDebugSphereMatchRow, 1) + DrawDebugHelperZ, SphereRadius, SphereSegments, RowColor(DrawDebugSphereMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugSphere(World, CellCenter(Origin, DrawDebugSphereMatchRow, 2) + DrawDebugHelperZ, SphereRadius, SphereSegments, RowColor(DrawDebugSphereMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugSphere(World, CellCenter(Origin, DrawDebugSphereMatchRow, 3) + DrawDebugHelperZ, SphereRadius, SphereSegments, RowColor(DrawDebugSphereMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				}
			}

			// Stacks above the UE_VLOG_BOX row (AABB variant via FQuat::Identity).
			// Two toggles share row 2: DrawDebugSolidBoxHelper gates cols 0/1 (solid AABB); DrawDebugBoxHelper gates cols 2/3 (wire AABB). Lets the solid and wire fast paths be A/B'd independently against the same VLog row.
			constexpr int32 DrawDebugBoxMatchRow = 2;
			if (UWorld* World = GetWorld())
			{
				if (DrawDebugSolidBoxHelper.Get())
				{
					DrawDebugSolidBox(World, CellCenter(Origin, DrawDebugBoxMatchRow, 0) + DrawDebugHelperZ, BoxExtent, RowColor(DrawDebugBoxMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugSolidBox(World, CellCenter(Origin, DrawDebugBoxMatchRow, 1) + DrawDebugHelperZ, BoxExtent, RowColor(DrawDebugBoxMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World);
				}
				if (DrawDebugBoxHelper.Get())
				{
					DrawDebugBox(World, CellCenter(Origin, DrawDebugBoxMatchRow, 2) + DrawDebugHelperZ, BoxExtent, RowColor(DrawDebugBoxMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugBox(World, CellCenter(Origin, DrawDebugBoxMatchRow, 3) + DrawDebugHelperZ, BoxExtent, RowColor(DrawDebugBoxMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				}
			}

			// Stacks above the UE_VLOG_OBOX row (oriented solid box). All 4 cols share the same FBox + FTransform (30 deg yaw + BoxExtent at cell center), matching the VLog OBox row's geometry. Only alpha varies.
			constexpr int32 DrawDebugSolidBoxTransformMatchRow = 3;
			if (DrawDebugSolidBoxTransformHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					const FBox OriginBox(-BoxExtent, BoxExtent);
					constexpr double YawDegrees = 30.0;
					const FQuat YawRotation(FVector::UpVector, FMath::DegreesToRadians(YawDegrees));
					auto MakeTransform = [&](const int32 Col)
						{
							return FTransform(YawRotation, CellCenter(Origin, DrawDebugSolidBoxTransformMatchRow, Col) + DrawDebugHelperZ, FVector::OneVector);
						};
					DrawDebugSolidBox(World, OriginBox, RowColor(DrawDebugSolidBoxTransformMatchRow, OpaqueAlpha), MakeTransform(0), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugSolidBox(World, OriginBox, RowColor(DrawDebugSolidBoxTransformMatchRow, HalfAlpha),   MakeTransform(1), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugSolidBox(World, OriginBox, RowColor(DrawDebugSolidBoxTransformMatchRow, OpaqueAlpha), MakeTransform(2), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugSolidBox(World, OriginBox, RowColor(DrawDebugSolidBoxTransformMatchRow, HalfAlpha),   MakeTransform(3), bNotPersistent, NoLifeTime, SDPG_World);
				}
			}

			// Stacks above the UE_VLOG_CONE row (apex at cell center, axis along +Z).
			constexpr int32 DrawDebugConeMatchRow = 4;
			if (DrawDebugConeHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					const FVector ConeDir = FVector::UpVector;
					DrawDebugCone(World, CellCenter(Origin, DrawDebugConeMatchRow, 0) + DrawDebugHelperZ, ConeDir, ConeLength, ConeAngle, ConeAngle, ConeSides, RowColor(DrawDebugConeMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCone(World, CellCenter(Origin, DrawDebugConeMatchRow, 1) + DrawDebugHelperZ, ConeDir, ConeLength, ConeAngle, ConeAngle, ConeSides, RowColor(DrawDebugConeMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCone(World, CellCenter(Origin, DrawDebugConeMatchRow, 2) + DrawDebugHelperZ, ConeDir, ConeLength, ConeAngle, ConeAngle, ConeSides, RowColor(DrawDebugConeMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCone(World, CellCenter(Origin, DrawDebugConeMatchRow, 3) + DrawDebugHelperZ, ConeDir, ConeLength, ConeAngle, ConeAngle, ConeSides, RowColor(DrawDebugConeMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				}
			}

			// Stacks above the UE_VLOG_CYLINDER row.
			constexpr int32 DrawDebugCylinderMatchRow = 5;
			if (DrawDebugCylinderHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					auto CylStart = [&](const int32 Col) { return CellCenter(Origin, DrawDebugCylinderMatchRow, Col) + FVector(0.0, 0.0, -CellLayoutHalfExtent) + DrawDebugHelperZ; };
					auto CylEnd = [&](const int32 Col) { return CellCenter(Origin, DrawDebugCylinderMatchRow, Col) + FVector(0.0, 0.0, CellLayoutHalfExtent) + DrawDebugHelperZ; };
					DrawDebugCylinder(World, CylStart(0), CylEnd(0), CylinderRadius, CylinderSegments, RowColor(DrawDebugCylinderMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCylinder(World, CylStart(1), CylEnd(1), CylinderRadius, CylinderSegments, RowColor(DrawDebugCylinderMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCylinder(World, CylStart(2), CylEnd(2), CylinderRadius, CylinderSegments, RowColor(DrawDebugCylinderMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCylinder(World, CylStart(3), CylEnd(3), CylinderRadius, CylinderSegments, RowColor(DrawDebugCylinderMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				}
			}

			// Stacks above the UE_VLOG_CAPSULE row.
			constexpr int32 DrawDebugCapsuleMatchRow = 6;
			if (DrawDebugCapsuleHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					DrawDebugCapsule(World, CellCenter(Origin, DrawDebugCapsuleMatchRow, 0) + DrawDebugHelperZ, CapsuleHalfHeight, CapsuleRadius, FQuat::Identity, RowColor(DrawDebugCapsuleMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCapsule(World, CellCenter(Origin, DrawDebugCapsuleMatchRow, 1) + DrawDebugHelperZ, CapsuleHalfHeight, CapsuleRadius, FQuat::Identity, RowColor(DrawDebugCapsuleMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCapsule(World, CellCenter(Origin, DrawDebugCapsuleMatchRow, 2) + DrawDebugHelperZ, CapsuleHalfHeight, CapsuleRadius, FQuat::Identity, RowColor(DrawDebugCapsuleMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCapsule(World, CellCenter(Origin, DrawDebugCapsuleMatchRow, 3) + DrawDebugHelperZ, CapsuleHalfHeight, CapsuleRadius, FQuat::Identity, RowColor(DrawDebugCapsuleMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				}
			}

			// Stacks above the UE_VLOG_ARROW row (default mag on cols 0/1, custom mag on cols 2/3 to mirror the VLog row's UE_VLOG_ARROW vs UE_VLOG_ARROW_MAG split).
			// DrawDebugDirectionalArrow's Thickness arg is left at 0 so the fast path is eligible (the sink contract is hairline-only).
			constexpr int32 DrawDebugArrowMatchRow = 8;
			if (DrawDebugArrowHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					constexpr float DefaultArrowMag = 10.0f;
					constexpr float CustomArrowMag = 4.0f;
					auto ArrowStart = [&](const int32 Col) { return CellCenter(Origin, DrawDebugArrowMatchRow, Col) + FVector(-CellLayoutHalfExtent, 0.0, 0.0) + DrawDebugHelperZ; };
					auto ArrowEnd = [&](const int32 Col) { return CellCenter(Origin, DrawDebugArrowMatchRow, Col) + FVector(CellLayoutHalfExtent, 0.0, 0.0) + DrawDebugHelperZ; };
					DrawDebugDirectionalArrow(World, ArrowStart(0), ArrowEnd(0), DefaultArrowMag, RowColor(DrawDebugArrowMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugDirectionalArrow(World, ArrowStart(1), ArrowEnd(1), DefaultArrowMag, RowColor(DrawDebugArrowMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugDirectionalArrow(World, ArrowStart(2), ArrowEnd(2), CustomArrowMag, RowColor(DrawDebugArrowMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugDirectionalArrow(World, ArrowStart(3), ArrowEnd(3), CustomArrowMag, RowColor(DrawDebugArrowMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				}
			}

			// Stacks above the UE_VLOG_WIRECIRCLE row; YAxis/ZAxis = (X, Y) so the circle lies in the XY plane (normal = +Z), matching the VLog row's UpVector convention.
			// Cols 0/1 are hairline to match UE_VLOG_WIRECIRCLE, cols 2/3 use ExtraThickThickness to match UE_VLOG_WIRECIRCLE_THICK. bDrawAxis stays false uniformly (VLog has no axis lines).
			constexpr int32 DrawDebugCircleMatchRow = 10;
			if (DrawDebugCircleHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					const FVector CircleYAxis(1.0, 0.0, 0.0);
					const FVector CircleZAxis(0.0, 1.0, 0.0);
					DrawDebugCircle(World, CellCenter(Origin, DrawDebugCircleMatchRow, 0) + DrawDebugHelperZ, CircleRadius, CircleSegments, RowColor(DrawDebugCircleMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness, CircleYAxis, CircleZAxis, false);
					DrawDebugCircle(World, CellCenter(Origin, DrawDebugCircleMatchRow, 1) + DrawDebugHelperZ, CircleRadius, CircleSegments, RowColor(DrawDebugCircleMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness, CircleYAxis, CircleZAxis, false);
					DrawDebugCircle(World, CellCenter(Origin, DrawDebugCircleMatchRow, 2) + DrawDebugHelperZ, CircleRadius, CircleSegments, RowColor(DrawDebugCircleMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ExtraThickThickness), CircleYAxis, CircleZAxis, /*bDrawAxis*/true);
					DrawDebugCircle(World, CellCenter(Origin, DrawDebugCircleMatchRow, 3) + DrawDebugHelperZ, CircleRadius, CircleSegments, RowColor(DrawDebugCircleMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ExtraThickThickness), CircleYAxis, CircleZAxis, /*bDrawAxis*/true);
				}
			}

			// Stacks above the UE_VLOG_MESH row (tetrahedron). Same vertex shape; cols vary alpha across the 4-column layout.
			constexpr int32 DrawDebugMeshMatchRow = 12;
			if (DrawDebugMeshHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					auto MakeVertices = [&](const int32 Col) -> TArray<FVector>
						{
							const FVector C = CellCenter(Origin, DrawDebugMeshMatchRow, Col) + DrawDebugHelperZ;
							return {
								C + FVector(-75.0, -50.0, -50.0),
								C + FVector(75.0, -50.0, -50.0),
								C + FVector(0.0, 75.0, -50.0),
								C + FVector(0.0, 0.0, 100.0),
							};
						};
					const TArray<int32> Indices =
					{
						0, 1, 2,
						0, 2, 3,
						0, 3, 1,
						1, 3, 2,
					};
					TArray<FVector> V0 = MakeVertices(0);
					TArray<FVector> V1 = MakeVertices(1);
					TArray<FVector> V2 = MakeVertices(2);
					TArray<FVector> V3 = MakeVertices(3);
					DrawDebugMesh(World, V0, Indices, RowColor(DrawDebugMeshMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugMesh(World, V1, Indices, RowColor(DrawDebugMeshMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugMesh(World, V2, Indices, RowColor(DrawDebugMeshMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugMesh(World, V3, Indices, RowColor(DrawDebugMeshMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World);
				}
			}

			// Stacks above the UE_VLOG_COORDINATESYSTEM row; thin/thick + opaque/half axis lines.
			// Color arg is unused by the helper (axes are always red/green/blue), so RowColor is passed for parity but does not show.
			constexpr int32 DrawDebugCoordSystemMatchRow = 14;
			if (DrawDebugCoordSystemHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					const FRotator Rotator = FRotator::ZeroRotator;
					constexpr float Scale = 100.0f;
					DrawDebugCoordinateSystem(World, CellCenter(Origin, DrawDebugCoordSystemMatchRow, 0) + DrawDebugHelperZ, Rotator, Scale, bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ThinThickness));
					DrawDebugCoordinateSystem(World, CellCenter(Origin, DrawDebugCoordSystemMatchRow, 1) + DrawDebugHelperZ, Rotator, Scale, bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ThinThickness));
					DrawDebugCoordinateSystem(World, CellCenter(Origin, DrawDebugCoordSystemMatchRow, 2) + DrawDebugHelperZ, Rotator, Scale, bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ThickThickness));
					DrawDebugCoordinateSystem(World, CellCenter(Origin, DrawDebugCoordSystemMatchRow, 3) + DrawDebugHelperZ, Rotator, Scale, bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ThickThickness));
				}
			}

			// Standalone DrawDebugCrosshairs row at a fresh row index (no VLog match); cols vary by alpha only since DrawDebugCrosshairs has no thickness arg.
			constexpr int32 DrawDebugCrosshairsMatchRow = 16;
			if (DrawDebugCrosshairsHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					const FRotator Rotator = FRotator::ZeroRotator;
					constexpr float Scale = 100.0f;
					DrawDebugCrosshairs(World, CellCenter(Origin, DrawDebugCrosshairsMatchRow, 0) + DrawDebugHelperZ, Rotator, Scale, RowColor(DrawDebugCrosshairsMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugCrosshairs(World, CellCenter(Origin, DrawDebugCrosshairsMatchRow, 1) + DrawDebugHelperZ, Rotator, Scale, RowColor(DrawDebugCrosshairsMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugCrosshairs(World, CellCenter(Origin, DrawDebugCrosshairsMatchRow, 2) + DrawDebugHelperZ, Rotator, Scale, RowColor(DrawDebugCrosshairsMatchRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugCrosshairs(World, CellCenter(Origin, DrawDebugCrosshairsMatchRow, 3) + DrawDebugHelperZ, Rotator, Scale, RowColor(DrawDebugCrosshairsMatchRow, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World);
				}
			}

			// Standalone DrawDebugCamera row at a fresh row index (no VLog match; the helper is a composite of DrawDebugCoordinateSystem + DrawDebugBox + 8x DrawDebugLine and inherits those fast paths transitively).
			// All 4 cols share the same camera (60 deg FOV at 1x scale); only alpha varies.
			constexpr int32 DrawDebugCameraRow = 17;
			if (DrawDebugCameraHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					constexpr float CameraFOV = 60.0f;
					constexpr float CameraScale = 1.0f;
					const FRotator CameraRotation = FRotator::ZeroRotator;
					DrawDebugCamera(World, CellCenter(Origin, DrawDebugCameraRow, 0) + DrawDebugHelperZ, CameraRotation, CameraFOV, CameraScale, RowColor(DrawDebugCameraRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugCamera(World, CellCenter(Origin, DrawDebugCameraRow, 1) + DrawDebugHelperZ, CameraRotation, CameraFOV, CameraScale, RowColor(DrawDebugCameraRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugCamera(World, CellCenter(Origin, DrawDebugCameraRow, 2) + DrawDebugHelperZ, CameraRotation, CameraFOV, CameraScale, RowColor(DrawDebugCameraRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugCamera(World, CellCenter(Origin, DrawDebugCameraRow, 3) + DrawDebugHelperZ, CameraRotation, CameraFOV, CameraScale, RowColor(DrawDebugCameraRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World);
				}
			}

			// Standalone DrawDebugAltCone row (no VLog match; sparse rect-pyramid composed of 20 lines via the fast path).
			// All 4 cols share the same cone geometry (narrow 25 deg, identical length); only alpha varies.
			constexpr int32 DrawDebugAltConeRow = 18;
			if (DrawDebugAltConeHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					const FRotator AltConeRotation = FRotator::ZeroRotator;
					constexpr float AltConeLength = 150.0f;
					constexpr float NarrowAngle = FMath::DegreesToRadians(25.0f);
					DrawDebugAltCone(World, CellCenter(Origin, DrawDebugAltConeRow, 0) + DrawDebugHelperZ, AltConeRotation, AltConeLength, NarrowAngle, NarrowAngle, RowColor(DrawDebugAltConeRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugAltCone(World, CellCenter(Origin, DrawDebugAltConeRow, 1) + DrawDebugHelperZ, AltConeRotation, AltConeLength, NarrowAngle, NarrowAngle, RowColor(DrawDebugAltConeRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugAltCone(World, CellCenter(Origin, DrawDebugAltConeRow, 2) + DrawDebugHelperZ, AltConeRotation, AltConeLength, NarrowAngle, NarrowAngle, RowColor(DrawDebugAltConeRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
					DrawDebugAltCone(World, CellCenter(Origin, DrawDebugAltConeRow, 3) + DrawDebugHelperZ, AltConeRotation, AltConeLength, NarrowAngle, NarrowAngle, RowColor(DrawDebugAltConeRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
				}
			}

			// Standalone DrawDebug2DDonut row. Matrix Y/Z axes = world +X/+Y so the donut lies in the XY plane (normal +Z) and reads as horizontal from a top-down camera.
			// All 4 cols share the same donut geometry (radii, segments, thickness); only alpha varies.
			constexpr int32 DrawDebug2DDonutRow = 19;
			if (DrawDebug2DDonutHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					constexpr float DonutInnerRadius = 50.0f;
					constexpr float DonutOuterRadius = 100.0f;
					constexpr int32 DonutSegments = 32;
					auto MakeMatrix = [&](const int32 Col)
						{
							FMatrix M = FMatrix::Identity;
							M.SetAxis(0, FVector(0.0, 0.0, 1.0));
							M.SetAxis(1, FVector(1.0, 0.0, 0.0));
							M.SetAxis(2, FVector(0.0, 1.0, 0.0));
							M.SetOrigin(CellCenter(Origin, DrawDebug2DDonutRow, Col) + DrawDebugHelperZ);
							return M;
						};
					DrawDebug2DDonut(World, MakeMatrix(0), DonutInnerRadius, DonutOuterRadius, DonutSegments, RowColor(DrawDebug2DDonutRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebug2DDonut(World, MakeMatrix(1), DonutInnerRadius, DonutOuterRadius, DonutSegments, RowColor(DrawDebug2DDonutRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebug2DDonut(World, MakeMatrix(2), DonutInnerRadius, DonutOuterRadius, DonutSegments, RowColor(DrawDebug2DDonutRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
					DrawDebug2DDonut(World, MakeMatrix(3), DonutInnerRadius, DonutOuterRadius, DonutSegments, RowColor(DrawDebug2DDonutRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
				}
			}

			// Standalone DrawDebugCircleArc row (Quat overload). Identity rotation => AxisX=+X_world, AxisY=+Y_world; arc lies in XY plane, sweeps from -AngleWidth to +AngleWidth around the +X direction.
			// All 4 cols share the same arc geometry; only alpha varies.
			constexpr int32 DrawDebugCircleArcRow = 20;
			if (DrawDebugCircleArcHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					constexpr float ArcRadius = 100.0f;
					constexpr float ArcHalfAngle = FMath::DegreesToRadians(45.0f);
					constexpr int32 ArcSegments = 16;
					const FQuat ArcRotation = FQuat::Identity;
					DrawDebugCircleArc(World, CellCenter(Origin, DrawDebugCircleArcRow, 0) + DrawDebugHelperZ, ArcRadius, ArcRotation, ArcHalfAngle, ArcSegments, RowColor(DrawDebugCircleArcRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCircleArc(World, CellCenter(Origin, DrawDebugCircleArcRow, 1) + DrawDebugHelperZ, ArcRadius, ArcRotation, ArcHalfAngle, ArcSegments, RowColor(DrawDebugCircleArcRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCircleArc(World, CellCenter(Origin, DrawDebugCircleArcRow, 2) + DrawDebugHelperZ, ArcRadius, ArcRotation, ArcHalfAngle, ArcSegments, RowColor(DrawDebugCircleArcRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
					DrawDebugCircleArc(World, CellCenter(Origin, DrawDebugCircleArcRow, 3) + DrawDebugHelperZ, ArcRadius, ArcRotation, ArcHalfAngle, ArcSegments, RowColor(DrawDebugCircleArcRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
				}
			}

			// Standalone DrawDebugSolidPlane row. Plane normal = +Z at world z = Origin.Z + DrawDebugHelperZOffset so the plane sits at the same height as the helper-row stack (CellCenter + DrawDebugHelperZ) and the closest-point projection lands exactly on each col's cell center.
			// Internally a composite of DrawDebugMesh (quad) + DrawDebugDirectionalArrow (white normal) - both already on the fast path, so this row inherits the migration transitively.
			// All 4 cols share the same plane size; only alpha varies.
			constexpr int32 DrawDebugSolidPlaneRow = 21;
			if (DrawDebugSolidPlaneHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					const FPlane Plane(FVector::UpVector, static_cast<float>(Origin.Z + DrawDebugHelperZOffset));
					constexpr float PlaneSize = 100.0f;
					DrawDebugSolidPlane(World, Plane, CellCenter(Origin, DrawDebugSolidPlaneRow, 0) + DrawDebugHelperZ, PlaneSize, RowColor(DrawDebugSolidPlaneRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugSolidPlane(World, Plane, CellCenter(Origin, DrawDebugSolidPlaneRow, 1) + DrawDebugHelperZ, PlaneSize, RowColor(DrawDebugSolidPlaneRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugSolidPlane(World, Plane, CellCenter(Origin, DrawDebugSolidPlaneRow, 2) + DrawDebugHelperZ, PlaneSize, RowColor(DrawDebugSolidPlaneRow, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World);
					DrawDebugSolidPlane(World, Plane, CellCenter(Origin, DrawDebugSolidPlaneRow, 3) + DrawDebugHelperZ, PlaneSize, RowColor(DrawDebugSolidPlaneRow, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World);
				}
			}
			// Standalone thick-shaft DrawDebugDirectionalArrow row (no VLog match). Validates the shaft / fin Thickness now routed through the sink; thick arrows previously fell back to the LineBatcher.
			// Cols 0/1 use ThickThickness, cols 2/3 ExtraThickThickness; alpha alternates opaque / half.
			constexpr int32 DrawDebugArrowThickRow = 22;
			if (DrawDebugArrowThickHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					constexpr float ThickArrowMag = 10.0f;
					auto ArrowStart = [&](const int32 Col) { return CellCenter(Origin, DrawDebugArrowThickRow, Col) + FVector(-CellLayoutHalfExtent, 0.0, 0.0) + DrawDebugHelperZ; };
					auto ArrowEnd = [&](const int32 Col) { return CellCenter(Origin, DrawDebugArrowThickRow, Col) + FVector(CellLayoutHalfExtent, 0.0, 0.0) + DrawDebugHelperZ; };
					DrawDebugDirectionalArrow(World, ArrowStart(0), ArrowEnd(0), ThickArrowMag, FColor(255, 0, 0, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ThickThickness));
					DrawDebugDirectionalArrow(World, ArrowStart(1), ArrowEnd(1), ThickArrowMag, FColor(255, 0, 0, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ThickThickness));
					DrawDebugDirectionalArrow(World, ArrowStart(2), ArrowEnd(2), ThickArrowMag, FColor(255, 0, 0, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ExtraThickThickness));
					DrawDebugDirectionalArrow(World, ArrowStart(3), ArrowEnd(3), ThickArrowMag, FColor(255, 0, 0, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ExtraThickThickness));
				}
			}

			// Standalone elliptical DrawDebugCircle row (no VLog match). Non-uniform Y / Z axes (1.6 / 0.6) trace an ellipse; validates the DrawEllipse primitive non-uniform circles now route through.
			// Cols 0/1 hairline at CircleSegments; cols 2/3 pass a degenerate segment count to A/B the >= 4 clamp.
			// The legacy path clamps in InternalDrawDebugCircle, the sink path inside UE::DebugDraw::Ellipse; both must render the same thick 4-gon.
			constexpr int32 DrawDebugEllipseRow = 23;
			if (DrawDebugEllipseHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					const FVector EllipseYAxis(1.6, 0.0, 0.0);
					const FVector EllipseZAxis(0.0, 0.6, 0.0);
					constexpr int32 DegenerateCircleSegments = 2;
					DrawDebugCircle(World, CellCenter(Origin, DrawDebugEllipseRow, 0) + DrawDebugHelperZ, CircleRadius, CircleSegments, FColor(0, 255, 0, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness, EllipseYAxis, EllipseZAxis, /*bDrawAxis*/false);
					DrawDebugCircle(World, CellCenter(Origin, DrawDebugEllipseRow, 1) + DrawDebugHelperZ, CircleRadius, CircleSegments, FColor(0, 255, 0, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness, EllipseYAxis, EllipseZAxis, /*bDrawAxis*/false);
					DrawDebugCircle(World, CellCenter(Origin, DrawDebugEllipseRow, 2) + DrawDebugHelperZ, CircleRadius, DegenerateCircleSegments, FColor(0, 255, 0, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ExtraThickThickness), EllipseYAxis, EllipseZAxis, /*bDrawAxis*/true);
					DrawDebugCircle(World, CellCenter(Origin, DrawDebugEllipseRow, 3) + DrawDebugHelperZ, CircleRadius, DegenerateCircleSegments, FColor(0, 255, 0, HalfAlpha), bNotPersistent, NoLifeTime, SDPG_World, static_cast<float>(ExtraThickThickness), EllipseYAxis, EllipseZAxis, /*bDrawAxis*/true);
				}
			}

			// Standalone elliptical DrawDebug2DDonut row (no VLog match). Non-uniform matrix Y / Z scale (1.6 / 0.6) makes the rings elliptical; validates the DrawEllipse-backed donut for non-uniform scale.
			// Cols 2/3 thicken; alpha alternates opaque / half.
			constexpr int32 DrawDebug2DDonutEllipseRow = 24;
			if (DrawDebug2DDonutEllipseHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					constexpr float DonutInnerRadius = 50.0f;
					constexpr float DonutOuterRadius = 100.0f;
					constexpr int32 DonutSegments = 32;
					auto MakeMatrix = [&](const int32 Col)
						{
							FMatrix M = FMatrix::Identity;
							M.SetAxis(0, FVector(0.0, 0.0, 1.0));
							M.SetAxis(1, FVector(1.6, 0.0, 0.0));
							M.SetAxis(2, FVector(0.0, 0.6, 0.0));
							M.SetOrigin(CellCenter(Origin, DrawDebug2DDonutEllipseRow, Col) + DrawDebugHelperZ);
							return M;
						};
					DrawDebug2DDonut(World, MakeMatrix(0), DonutInnerRadius, DonutOuterRadius, DonutSegments, FColor(0, 0, 255, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebug2DDonut(World, MakeMatrix(1), DonutInnerRadius, DonutOuterRadius, DonutSegments, FColor(0, 0, 255, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebug2DDonut(World, MakeMatrix(2), DonutInnerRadius, DonutOuterRadius, DonutSegments, FColor(0, 0, 255, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
					DrawDebug2DDonut(World, MakeMatrix(3), DonutInnerRadius, DonutOuterRadius, DonutSegments, FColor(0, 0, 255, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
				}
			}

			// Standalone DrawDebugCircleArc row using the Direction overload (no VLog match). Validates the direction-basis arc path flagged in DrawDebugHelpers.cpp; the FQuat overload is covered by row 20.
			// Cols 0/1 hairline, cols 2/3 ExtraThickThickness; alpha alternates opaque / half.
			constexpr int32 DrawDebugCircleArcDirRow = 25;
			if (DrawDebugCircleArcDirHelper.Get())
			{
				if (UWorld* World = GetWorld())
				{
					constexpr float ArcRadius = 100.0f;
					constexpr float ArcHalfAngle = FMath::DegreesToRadians(45.0f);
					constexpr int32 ArcSegments = 16;
					const FVector ArcDirection = FVector::ForwardVector;
					DrawDebugCircleArc(World, CellCenter(Origin, DrawDebugCircleArcDirRow, 0) + DrawDebugHelperZ, ArcRadius, ArcDirection, ArcHalfAngle, ArcSegments, FColor(255, 255, 0, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCircleArc(World, CellCenter(Origin, DrawDebugCircleArcDirRow, 1) + DrawDebugHelperZ, ArcRadius, ArcDirection, ArcHalfAngle, ArcSegments, FColor(255, 255, 0, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
					DrawDebugCircleArc(World, CellCenter(Origin, DrawDebugCircleArcDirRow, 2) + DrawDebugHelperZ, ArcRadius, ArcDirection, ArcHalfAngle, ArcSegments, FColor(255, 255, 0, OpaqueAlpha), bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
					DrawDebugCircleArc(World, CellCenter(Origin, DrawDebugCircleArcDirRow, 3) + DrawDebugHelperZ, ArcRadius, ArcDirection, ArcHalfAngle, ArcSegments, FColor(255, 255, 0, HalfAlpha),   bNotPersistent, NoLifeTime, SDPG_World, ExtraThickThickness);
				}
			}

		}  // if (bDrawHelpers)
	}

	void debug_draw_validation_component::DrawStressPrimitives(const FVector& InOrigin)
	{
		using namespace debug_draw_validation;

		const int32 Count = static_cast<int32>(StressPrimitiveCount.Get());
		if (Count <= 0)
		{
			return;
		}

		UWorld* World = GetWorld();
		if (World == nullptr)
		{
			return;
		}

		const Estress_primitive_type PrimitiveType = StressPrimitiveType.Get();
		const double VolumeRadius = StressVolumeRadius.Get();

		// Deterministic seed so A/B captures use identical positions / colors. Fixed across frames; the workload is otherwise identical each tick, which makes stat unit and CSV deltas read cleanly.
		constexpr int32 StressSeed = 12345;
		FRandomStream Stream(StressSeed);

		// Below 255 routes every stress primitive through WD-Translucent (per-view-family camera-sorted upload); only observable on the shader pipeline.
		const uint8 PrimitiveAlpha = static_cast<uint8>(FMath::Clamp(static_cast<int32>(StressPrimitiveAlpha.Get()), 0, 255));

		// Per-primitive shape parameters are baked here so the inner loop only pays for one DrawDebug* call plus random offset / color generation.
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const FVector Position = InOrigin + FVector(
				Stream.FRandRange(-VolumeRadius, VolumeRadius),
				Stream.FRandRange(-VolumeRadius, VolumeRadius),
				Stream.FRandRange(-VolumeRadius, VolumeRadius));
			const FColor Color(
				static_cast<uint8>(Stream.RandRange(0, 255)),
				static_cast<uint8>(Stream.RandRange(0, 255)),
				static_cast<uint8>(Stream.RandRange(0, 255)),
				PrimitiveAlpha);

			switch (PrimitiveType)
			{
			case Estress_primitive_type::Line:
				DrawDebugLine(World, Position, Position + FVector(50.0, 0.0, 0.0), Color, bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				break;
			case Estress_primitive_type::Point:
				DrawDebugPoint(World, Position, /*Size*/8.0f, Color, bNotPersistent, NoLifeTime, SDPG_World);
				break;
			case Estress_primitive_type::Sphere:
				DrawDebugSphere(World, Position, /*Radius*/25.0f, /*Segments*/12, Color, bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				break;
			case Estress_primitive_type::Box:
				DrawDebugBox(World, Position, /*Extent*/FVector(20.0, 20.0, 20.0), Color, bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				break;
			case Estress_primitive_type::Capsule:
				DrawDebugCapsule(World, Position, /*HalfHeight*/30.0f, /*Radius*/15.0f, FQuat::Identity, Color, bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				break;
			case Estress_primitive_type::Cylinder:
				DrawDebugCylinder(World, Position - FVector(0.0, 0.0, 15.0), Position + FVector(0.0, 0.0, 15.0), /*Radius*/15.0f, /*Segments*/12, Color, bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				break;
			case Estress_primitive_type::Cone:
				DrawDebugCone(World, Position, FVector::UpVector, /*Length*/40.0f, /*AngleWidth*/FMath::DegreesToRadians(25.0f), /*AngleHeight*/FMath::DegreesToRadians(25.0f), /*NumSides*/12, Color, bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				break;
			case Estress_primitive_type::Circle:
				DrawDebugCircle(World, Position, /*Radius*/25.0, /*Segments*/24, Color, bNotPersistent, NoLifeTime, SDPG_World, 0.f, FVector(1.0, 0.0, 0.0), FVector(0.0, 1.0, 0.0), /*bDrawAxis*/false);
				break;
			case Estress_primitive_type::Arrow:
				DrawDebugDirectionalArrow(World, Position, Position + FVector(50.0, 0.0, 0.0), /*ArrowSize*/10.0f, Color, bNotPersistent, NoLifeTime, SDPG_World, HairlineThickness);
				break;
			case Estress_primitive_type::Mesh:
			{
				const TArray<FVector> Vertices =
				{
					Position + FVector(-20.0, -15.0, -15.0),
					Position + FVector(20.0, -15.0, -15.0),
					Position + FVector(0.0,  20.0, -15.0),
					Position + FVector(0.0,   0.0,  25.0),
				};
				static const TArray<int32> TetraIndices =
				{
					0, 1, 2,
					0, 2, 3,
					0, 3, 1,
					1, 3, 2,
				};
				DrawDebugMesh(World, Vertices, TetraIndices, Color, bNotPersistent, NoLifeTime, SDPG_World);
				break;
			}
			default:
				// Adding a value to Estress_primitive_type (.native.verse) requires a matching case here; checkNoEntry surfaces the gap on first hit instead of silently rendering nothing.
				checkNoEntry();
				break;
			}
		}
	}

} // verse
