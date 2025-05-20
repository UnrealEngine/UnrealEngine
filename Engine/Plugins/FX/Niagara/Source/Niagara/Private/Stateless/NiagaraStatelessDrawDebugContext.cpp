// Copyright Epic Games, Inc. All Rights Reserved.

#include "Stateless/NiagaraStatelessDrawDebugContext.h"
#include "DrawDebugHelpers.h"

#include "Components/LineBatchComponent.h"
#include "Engine/World.h"
#include "Misc/LargeWorldRenderPosition.h"

#if WITH_EDITOR
FNiagaraStatelessDrawDebugContext::FNiagaraStatelessDrawDebugContext(UWorld* InWorld, const FTransform& InLocalToWorld, bool bIsLocalSpace)
	: World(InWorld)
	, LocalToWorld(InLocalToWorld)
{
	bApplyLocalToWorld[int(ENiagaraCoordinateSpace::Simulation)]	= bIsLocalSpace;
	bApplyLocalToWorld[int(ENiagaraCoordinateSpace::World)]			= false;
	bApplyLocalToWorld[int(ENiagaraCoordinateSpace::Local)]			= true;

	LWCTileOffset = FVector(FLargeWorldRenderScalar::GetTileFor(LocalToWorld.GetTranslation())) * UE_LWC_RENDER_TILE_SIZE;
}

void FNiagaraStatelessDrawDebugContext::DrawAxis(const FVector& Origin, const FQuat& Rotation, float Scale) const
{
	DrawDebugCoordinateSystem(World, Origin, FRotator(Rotation), Scale);
}

void FNiagaraStatelessDrawDebugContext::DrawArrow(const FVector& Origin, const FVector& DirectionWithLength, const FColor& Color) const
{
	const float Len = static_cast<float>(DirectionWithLength.Length());
	if (Len > UE_SMALL_NUMBER)
	{
		DrawDebugDirectionalArrow(
			World,
			Origin,
			Origin + DirectionWithLength,
			Len,
			Color
		);
	}
}

void FNiagaraStatelessDrawDebugContext::DrawBox(const FVector& Center, const FQuat& Rotation, const FVector& Extent, const FColor& Color) const
{
	DrawDebugBox(
		World,
		Center,
		Extent,
		Rotation,
		Color
	);
}

void FNiagaraStatelessDrawDebugContext::DrawCone(const FVector& Origin, const FQuat& Rotation, float Angle, float Length, const FColor& Color) const
{
	DrawDebugCone(
		World,
		Origin,
		Rotation.GetAxisZ(),
		Length,
		FMath::DegreesToRadians(Angle),
		FMath::DegreesToRadians(Angle),
		16,
		Color
	);
}

void FNiagaraStatelessDrawDebugContext::DrawCylinder(const FVector& Center, const FQuat& Rotation, float CylinderHeight, float CylinderRadius, float CylinderHeightMidpoint, const FColor& Color) const
{
	const FVector Axis = Rotation.RotateVector(FVector::ZAxisVector);
	const float Offset = -CylinderHeightMidpoint * CylinderHeight;

	DrawDebugCylinder(
		World,
		Center + (Axis * Offset),
		Center + (Axis * (Offset + CylinderHeight)),
		CylinderRadius,
		12,
		Color
	);
}

void FNiagaraStatelessDrawDebugContext::DrawCircle(const FVector& Center, const FQuat& Rotation, const float Radius, const FColor& Color) const
{
	if (ULineBatchComponent* LineBatcher = World->GetLineBatcher(UWorld::ELineBatcherType::World))
	{
		int32 Segments = 16;
		const float AngleStep = 2.f * UE_PI / float(Segments);

		const FVector AxisX = Rotation.RotateVector(FVector::XAxisVector);
		const FVector AxisY = Rotation.RotateVector(FVector::YAxisVector);

		TArray<FBatchedLine> Lines;
		Lines.Empty(Segments);

		float Angle = 0.f;
		while (Segments--)
		{
			const FVector Vertex1 = Center + Radius * (AxisX * FMath::Cos(Angle) + AxisY * FMath::Sin(Angle));
			Angle += AngleStep;
			const FVector Vertex2 = Center + Radius * (AxisX * FMath::Cos(Angle) + AxisY * FMath::Sin(Angle));
			Lines.Emplace(Vertex1, Vertex2, Color, -1.0f, 0.0f, 0);
		}
		LineBatcher->DrawLines(Lines);
	}
}

void FNiagaraStatelessDrawDebugContext::DrawRing(const FVector& Center, const FQuat& Rotation, const float InnerRadius, const float OuterRadius, float Distribution, const FColor& Color) const
{
	if (ULineBatchComponent* LineBatcher = World->GetLineBatcher(UWorld::ELineBatcherType::World))
	{
		const int32 NumSegments = 16;
		const float AngleStep = -2.f * UE_PI * FMath::Clamp(1.0f - Distribution, 0.0f, 1.0f) / float(NumSegments);

		const FVector AxisX = Rotation.RotateVector(FVector::XAxisVector);
		const FVector AxisY = Rotation.RotateVector(FVector::YAxisVector);

		TArray<FBatchedLine> Lines;
		Lines.Empty(2 + (NumSegments * 2));

		const bool bDrawCaps = FMath::IsNearlyEqual(Distribution, 0.0f) == false;
		for (int32 i=0; i < NumSegments; ++i)
		{
			const FVector Curr = AxisX * FMath::Cos(AngleStep * float(i + 0)) + AxisY * FMath::Sin(AngleStep * float(i + 0));
			const FVector Next = AxisX * FMath::Cos(AngleStep * float(i + 1)) + AxisY * FMath::Sin(AngleStep * float(i + 1));
			const FVector CurrInner = Center + InnerRadius * Curr;
			const FVector NextInner = Center + InnerRadius * Next;
			const FVector CurrOuter = Center + OuterRadius * Curr;
			const FVector NextOuter = Center + OuterRadius * Next;

			if (bDrawCaps && i == 0)
			{
				Lines.Emplace(CurrInner, CurrOuter, Color, -1.0f, 0.0f, 0);
			}
			if (bDrawCaps && i == NumSegments - 1)
			{
				Lines.Emplace(NextInner, NextOuter, Color, -1.0f, 0.0f, 0);
			}

			Lines.Emplace(CurrInner, NextInner, Color, -1.0f, 0.0f, 0);
			Lines.Emplace(CurrOuter, NextOuter, Color, -1.0f, 0.0f, 0);
		}
		LineBatcher->DrawLines(Lines);
	}
}

void FNiagaraStatelessDrawDebugContext::DrawSphere(const FVector& Center, const float Radius, const FColor& Color) const
{
	DrawDebugSphere(
		World,
		Center,
		Radius,
		16,
		Color
	);
}

FQuat FNiagaraStatelessDrawDebugContext::TransformRotation(ENiagaraCoordinateSpace SourceSpace, const FQuat4f& Rotation) const
{
	return bApplyLocalToWorld[int(SourceSpace)] ? LocalToWorld.TransformRotation(FQuat(Rotation)) : FQuat(Rotation);
}

FVector FNiagaraStatelessDrawDebugContext::TransformPosition(ENiagaraCoordinateSpace SourceSpace, const FVector3f& Position) const
{
	return bApplyLocalToWorld[int(SourceSpace)] ? LocalToWorld.TransformPosition(FVector(Position)) : FVector(Position) + LWCTileOffset;
}

FVector FNiagaraStatelessDrawDebugContext::TransformVector(ENiagaraCoordinateSpace SourceSpace, const FVector3f& Vector) const
{
	return bApplyLocalToWorld[int(SourceSpace)] ? LocalToWorld.TransformVector(FVector(Vector)) : FVector(Vector);
}

FVector FNiagaraStatelessDrawDebugContext::TransformVectorNoScale(ENiagaraCoordinateSpace SourceSpace, const FVector3f& Vector) const
{
	return bApplyLocalToWorld[int(SourceSpace)] ? LocalToWorld.TransformVectorNoScale(FVector(Vector)) : FVector(Vector);
}
#endif
