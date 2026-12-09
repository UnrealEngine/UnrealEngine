// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyVolumeDebugHelpers.h"

#if WITH_EDITOR

#include "PrimitiveDrawingUtils.h"
#include "Engine/EngineTypes.h"

void RetargetVolumeTargetSourceTfm(FTransform& OutRetargetTfm, FVector& OutRetargetScale, FTransform SourceTfm, FTransform TargetTfm)
{
	OutRetargetScale = SourceTfm.GetScale3D() / TargetTfm.GetScale3D();
	SourceTfm.RemoveScaling();
	TargetTfm.RemoveScaling();
	OutRetargetTfm = TargetTfm.Inverse() * SourceTfm;
}

void DebugDrawBodies(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& BaseTransform,
	double Scale,
	const TArray<FDebugDrawBodyInfo>& Bodies,
	bool bBakedData)
{
	for (const FDebugDrawBodyInfo& BodyInfo : Bodies)
	{
		FTransform RetargetNoScale = BodyInfo.RetargetTfm;
		RetargetNoScale.RemoveScaling();
		FTransform CompTfm = RetargetNoScale * BodyInfo.BoneTfm * BaseTransform;

		const FLinearColor TrackingColor = (bBakedData) ? FLinearColor::Black : FLinearColor(0.0f, 0.6f, 0.0f); // darkened green
		const FLinearColor EffectorColor = (bBakedData) ? FLinearColor::Gray : FLinearColor(0.6f, 0.55f, 0.0f); // darkened yellow

		const FLinearColor ShapeColor = (BodyInfo.bIsTrackingVolume) ? TrackingColor : EffectorColor;
		for (const FRelativeBodyVolumeShape& BodyShape : BodyInfo.Shapes)
		{
			DrawDebugVolumeBody(InPDI, CompTfm, Scale * BodyInfo.Scale, BodyShape, ShapeColor);
		}
	}
}

void DrawDebugVolumeBody(
	FPrimitiveDrawInterface* InPDI,
	const FTransform& ParentTransform,
	const FVector& Scale,
	const FRelativeBodyVolumeShape& Shape,
	const FLinearColor& Color)
{
	const FVector AbsBodyScale = (ParentTransform.GetScale3D() * Scale).GetAbs();
	FTransform ParentTransformNoScale(ParentTransform);
	ParentTransformNoScale.RemoveScaling();

	const FTransform BodyFrame = FTransform(Shape.Rotation, Shape.Offset) * ParentTransformNoScale;
	DrawOrientedVolume(InPDI, AbsBodyScale, BodyFrame, Shape, Color, SDPG_Foreground, 0.0f);
}

void DrawOrientedVolume(
	FPrimitiveDrawInterface* InPDI,
	const FVector& BodyScale,
	const FTransform& BodyFrame,
	const FRelativeBodyVolumeShape& Shape,
	const FLinearColor& InColor,
	uint8 InDepthPriority,
	float InThickness)
{
	const FVector Center = BodyFrame.GetLocation();
	const FVector UnitX = BodyFrame.GetUnitAxis(EAxis::X);
	const FVector UnitY = BodyFrame.GetUnitAxis(EAxis::Y);
	const FVector UnitZ = BodyFrame.GetUnitAxis(EAxis::Z);

	const FVector HalfExtents = Shape.ScaleSize * BodyScale;

	constexpr int32 NumSegments = 32;
	constexpr double AngleStep = 2.0 * PI / NumSegments;
	constexpr int32 HalfSegments = NumSegments / 2;
	constexpr double HalfAngleStep = PI / HalfSegments;

	// Draws a full elliptic ring centered at RingCenter in the plane spanned by A and B
	auto DrawEllipseRingAt = [&](const FVector& RingCenter, const FVector& InA, double InRadiusA, const FVector& InB, double InRadiusB)
	{
		FVector Prev = RingCenter + InA * InRadiusA;
		for (int32 i = 1; i <= NumSegments; ++i)
		{
			const double Angle = i * AngleStep;
			const FVector Curr = RingCenter + InA * (InRadiusA * FMath::Cos(Angle)) + InB * (InRadiusB * FMath::Sin(Angle));
			InPDI->DrawLine(Prev, Curr, InColor, InDepthPriority, InThickness);
			Prev = Curr;
		}
	};

	// Draws a half-ring (hemisphere profile) from 0 to PI in the plane of AxisAlong × AxisLateral
	// AxisAlong points outward (away from center), AxisLateral is perpendicular
	auto DrawHalfRing = [&](const FVector& ArcCenter, const FVector& AxisAlong, const FVector& AxisLateral, double Radius)
	{
		FVector Prev = ArcCenter + AxisLateral * Radius;
		for (int32 i = 1; i <= HalfSegments; ++i)
		{
			const double Angle = i * HalfAngleStep;
			const FVector Curr = ArcCenter + AxisLateral * (Radius * FMath::Cos(Angle)) + AxisAlong * (Radius * FMath::Sin(Angle));
			InPDI->DrawLine(Prev, Curr, InColor, InDepthPriority, InThickness);
			Prev = Curr;
		}
	};

	// 4 connecting lines between two cap centers at ±AxisX*Radius, ±AxisY*Radius
	auto DrawConnectingLines = [&](const FVector& CapA, const FVector& CapB, const FVector& AxisX, const FVector AxisY, double Radius)
	{
		const FVector Offsets[4] = {
			AxisX * Radius,
			-AxisX * Radius,
			AxisY * Radius,
			-AxisY * Radius,
		};
		for (const FVector& Off : Offsets)
		{
			InPDI->DrawLine(CapA + Off, CapB + Off, InColor, InDepthPriority, InThickness);
		}
	};

	// Half-ellipse arc: draws from -InA*RadiusA through +InB*RadiusB to +InA*RadiusA (the dome profile)
	auto DrawHalfEllipseRing = [&](const FVector& ArcCenter, const FVector& InA, double InRadiusA,
		const FVector& InB, double InRadiusB)
	{
		FVector Prev = ArcCenter - InA * InRadiusA; // start at -A (equator edge)
		for (int32 i = 1; i <= HalfSegments; ++i)
		{
			const double Angle = -PI * 0.5 + i * HalfAngleStep; // -PI/2 to +PI/2
			const FVector Curr = ArcCenter + InA * (InRadiusA * FMath::Sin(Angle)) + InB * (InRadiusB * FMath::Cos(Angle));
			InPDI->DrawLine(Prev, Curr, InColor, InDepthPriority, InThickness);
			Prev = Curr;
		}
	};

	const ERelativeBodyVolumeShapeType ShapeType = Shape.ShapeType;
	if (ShapeType == ERelativeBodyVolumeShapeType::HalfEllipsoid)
	{
		// Full equator ring (flat face outline) in XY plane
		DrawEllipseRingAt(Center, UnitX, HalfExtents.X, UnitY, HalfExtents.Y);
		// Dome half-arcs in XZ and YZ planes (dome faces +Z)
		DrawHalfEllipseRing(Center, UnitX, HalfExtents.X, UnitZ, HalfExtents.Z);
		DrawHalfEllipseRing(Center, UnitY, HalfExtents.Y, UnitZ, HalfExtents.Z);
	}
	else if (ShapeType == ERelativeBodyVolumeShapeType::Ellipsoid)
	{
		DrawEllipseRingAt(Center, UnitX, HalfExtents.X, UnitY, HalfExtents.Y);
		DrawEllipseRingAt(Center, UnitX, HalfExtents.X, UnitZ, HalfExtents.Z);
		DrawEllipseRingAt(Center, UnitY, HalfExtents.Y, UnitZ, HalfExtents.Z);
	}
	else if (ShapeType == ERelativeBodyVolumeShapeType::Capsule)
	{
		const double HalfLen = HalfExtents.Z-HalfExtents.X;
		const double Radius = HalfExtents.X;
		const FVector CapA = Center + UnitZ * HalfLen;   // +Z cap
		const FVector CapB = Center - UnitZ * HalfLen;   // -Z cap

		// Circles at each cap
		DrawEllipseRingAt(CapA, UnitX, Radius, UnitY, Radius);
		DrawEllipseRingAt(CapB, UnitX, Radius, UnitY, Radius);
		// Connecting lines
		DrawConnectingLines(CapA, CapB, UnitX, UnitY, Radius);
		// Hemisphere arcs at +Z cap (outward = +Z)
		DrawHalfRing(CapA, UnitZ, UnitX, Radius);
		DrawHalfRing(CapA, UnitZ, UnitY, Radius);
		// Hemisphere arcs at -Z cap (outward = -Z)
		DrawHalfRing(CapB, -UnitZ, UnitX, Radius);
		DrawHalfRing(CapB, -UnitZ, UnitY, Radius);
	}
	else if (ShapeType == ERelativeBodyVolumeShapeType::Sphere)
	{
		const double Radius = FMath::Max3(HalfExtents.X, HalfExtents.Y, HalfExtents.Z);
		DrawEllipseRingAt(Center, UnitX, Radius, UnitY, Radius);
		DrawEllipseRingAt(Center, UnitX, Radius, UnitZ, Radius);
		DrawEllipseRingAt(Center, UnitY, Radius, UnitZ, Radius);
	}
	else // Box (default)
	{
		DrawOrientedWireBox(InPDI, Center, UnitX, UnitY, UnitZ,HalfExtents, InColor, InDepthPriority, InThickness);
	}
}

#endif // WITH_EDITOR
