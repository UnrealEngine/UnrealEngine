// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "Templates/SharedPointer.h"

namespace verse
{
	class spot_light_component;
}

namespace UE::InteractiveVisualizers
{
	class ITransformer;
}

namespace UE::InteractiveVisualizers::Entity
{

/** Reach a light falls back to when its optional _AttenuationRadius holds none. */
constexpr double DefaultAttenuationRadius = 1000.0;

//////////////////////////////////////////////////////////////////////////
// Handle placement

/** On a circle of Radius about the origin, sweeping from forward +X towards OutwardAxisLocal. */
FVector GetRadialHandleOffsetLocal(double AngleDegrees, double Radius, const FVector& OutwardAxisLocal);

/**
 * Held off the origin, so a source shape dragged to zero still leaves something to grab. Source handles sit
 * on distinct axes, so they separate as soon as the camera is near enough to see a shape that small.
 */
constexpr double MinSourceHandleOffset = 2.0;

FVector GetSourceHandleLocal(double Offset, const FVector& OutwardAxisLocal);

FVector GetAttenuationRadiusHandleLocal(double AttenuationRadius);

//////////////////////////////////////////////////////////////////////////
// Cone angles

/** Verse authoring range; the renderer's wider 88.9 clamp is only a safety limit. */
constexpr double MinOuterConeAngleDegrees = 1.0;
constexpr double MaxOuterConeAngleDegrees = 80.0;

constexpr double MinInnerConeAngleDegrees = 0.0;
constexpr double MaxInnerConeAngleDegrees = 80.0;

/** Placement floor only: on the axis a cone handle coincides with the attenuation one and loses the pick. */
constexpr double MinConeHandleAngleDegrees = 2.0;

/** Held at the inner cone angle, so a drag cannot push past it and drag it down in turn. */
double GetMinDraggableOuterConeAngleDegrees(verse::spot_light_component& Spot);

/** Held at the outer cone angle, for the mirror-image reason. */
double GetMaxDraggableInnerConeAngleDegrees(verse::spot_light_component& Spot);

/**
 * On the spherical cap the visualizer draws. OutwardAxisLocal is radial, perpendicular to forward +X.
 * Held off the axis by MinConeHandleAngleDegrees, so the handle stops tracking the value below that.
 */
FVector GetConeHandleLocal(double ConeAngleDegrees, double ConeRadius, const FVector& OutwardAxisLocal);

//////////////////////////////////////////////////////////////////////////
// Barn doors

/** The verse authoring range. URectLightComponent clamps the rendered flap two degrees short of it. */
constexpr double MinBarnDoorAngleDegrees = 0.0;
constexpr double MaxBarnDoorAngleDegrees = 90.0;

//////////////////////////////////////////////////////////////////////////
// Transformers
//

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeAttenuationRadiusTransformer(
	UE::Editor::DataStorage::RowHandle Row);

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeSourceRadiusTransformer(
	UE::Editor::DataStorage::RowHandle Row,
	const FVector& OutwardAxisLocal);

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeSourceLengthTransformer(
	UE::Editor::DataStorage::RowHandle Row,
	const FVector& OutwardAxisLocal);

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeSourceWidthTransformer(
	UE::Editor::DataStorage::RowHandle Row,
	const FVector& OutwardAxisLocal);

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeSourceHeightTransformer(
	UE::Editor::DataStorage::RowHandle Row,
	const FVector& OutwardAxisLocal);

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeOuterConeAngleTransformer(
	UE::Editor::DataStorage::RowHandle Row,
	double ConeRadius,
	const FVector& OutwardAxisLocal);

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeInnerConeAngleTransformer(
	UE::Editor::DataStorage::RowHandle Row,
	double ConeRadius,
	const FVector& OutwardAxisLocal);

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeBarnDoorAngleTransformer(
	UE::Editor::DataStorage::RowHandle Row,
	double FlapLength,
	const FVector& OutwardAxisLocal);

TSharedRef<UE::InteractiveVisualizers::ITransformer> MakeBarnDoorLengthTransformer(
	UE::Editor::DataStorage::RowHandle Row,
	const FVector& FlapDirectionLocal);

} // namespace UE::InteractiveVisualizers::Entity
