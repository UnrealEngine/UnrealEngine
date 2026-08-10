// Copyright Epic Games, Inc. All Rights Reserved.

#include "DoodleView.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

// Reciprocal per axis, treating near-zero components as zero to avoid divide-by-zero.
FVector2f SafeInverse(FVector2f InVector)
{
	return FVector2f(
		FMath::IsNearlyZero(InVector.X) ? 0.f : 1.f / InVector.X,
		FMath::IsNearlyZero(InVector.Y) ? 0.f : 1.f / InVector.Y);
}

} // Anonymous namespace
} // Private

bool FViewport::Equals(const FViewport& InOther, float InTolerance) const
{
	return Position.Equals(InOther.Position, InTolerance)
		&& Size.Equals(InOther.Size, InTolerance);
}

FViewTransform::FViewTransform(FArguments InArgs)
	: ViewBox(MoveTemp(InArgs.ViewBox))
	, Viewport(MoveTemp(InArgs.Viewport))
{
	// Per-axis scale: maps a length in view box space to viewport space.
	VectorScale = Viewport.Size * Private::SafeInverse(ViewBox.Size);

	switch (InArgs.SizeMode)
	{
	case ESizeMode::Fit:
		VectorScale = FVector2f(VectorScale.GetMin());
		ScalarScale = VectorScale.X;
		break;

	case ESizeMode::FitWidth:
		VectorScale = FVector2f(VectorScale.X);
		ScalarScale = VectorScale.X;
		break;

	case ESizeMode::FitHeight:
		VectorScale = FVector2f(VectorScale.Y);
		ScalarScale = VectorScale.Y;
		break;

	case ESizeMode::Fill:
		VectorScale = FVector2f(VectorScale.GetMax());
		ScalarScale = VectorScale.X;
		break;

	case ESizeMode::Stretch:
	default:
		ScalarScale = FMath::Sqrt(VectorScale.X * VectorScale.Y);;
		break;
	}

	// Keep the point transform consistent with the chosen vector scale.
	UVScale = VectorScale * Private::SafeInverse(Viewport.Size);

	// Center the scaled content within the viewport (no-op for Stretch).
	Viewport.Position += (Viewport.Size - ViewBox.Size * VectorScale) * 0.5f;
}

FViewTransform::FViewTransform(FDirectArguments InArgs)
	: ViewBox(MoveTemp(InArgs.ViewBox))
	, VectorScale(InArgs.VectorScale)
	, ScalarScale(InArgs.ScalarScale)
{
	Viewport.Position = InArgs.ViewportPosition;
	Viewport.Size = FVector2f::UnitVector;
	UVScale = VectorScale;
}

bool FViewTransform::Equals(const FViewTransform& InOther, float InTolerance) const
{
	return VectorScale.Equals(InOther.VectorScale, InTolerance)
		&& FMath::IsNearlyEqual(ScalarScale, InOther.ScalarScale, InTolerance)
		&& Viewport.Equals(InOther.Viewport, InTolerance)
		&& ViewBox.Position.Equals(InOther.ViewBox.Position, InTolerance)
		&& ViewBox.Size.Equals(InOther.ViewBox.Size, InTolerance);
}

FVector2f FViewTransform::TransformPoint(FVector2f InPoint) const
{
	// Transform the view box space point into UV, then map into the target viewport
	const FVector2f UV = (InPoint - ViewBox.Position) * UVScale;
	return Viewport.Position + UV * Viewport.Size;
}

FVector2f FViewTransform::TransformVector(FVector2f InVector) const
{
	return InVector * VectorScale;
}

float FViewTransform::TransformScalar(float InScalar) const
{
	return InScalar * ScalarScale;
}

FVector2f FViewTransform::InverseTransformPoint(FVector2f InPoint) const
{
	// Map the viewport space point back into UV, then into the view box.
	const FVector2f UV = (InPoint - Viewport.Position) * Private::SafeInverse(Viewport.Size);
	return ViewBox.Position + UV * Private::SafeInverse(UVScale);
}

FVector2f FViewTransform::InverseTransformVector(FVector2f InVector) const
{
	return InVector * Private::SafeInverse(VectorScale);
}

float FViewTransform::InverseTransformScalar(float InScalar) const
{
	return FMath::IsNearlyZero(ScalarScale) ? 0.f : InScalar / ScalarScale;
}

} // UE::Doodle
