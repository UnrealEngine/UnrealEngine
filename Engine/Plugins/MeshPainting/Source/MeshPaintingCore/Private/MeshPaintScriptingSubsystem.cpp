// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintScriptingSubsystem.h"

#include "Components/StaticMeshComponent.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MeshPaintDataOps.h"
#include "MeshPaintStrokeUtils.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MeshPaintScriptingSubsystem)

#define LOCTEXT_NAMESPACE "MeshPaintScriptingSubsystem"

namespace UE::MeshPaintingCore::Private
{
	/** Raises, and returns false, if a component is null. */
	bool ValidateComponents(TConstArrayView<UMeshComponent*> InComponents)
	{
		for (int32 ComponentIndex = 0; ComponentIndex < InComponents.Num(); ++ComponentIndex)
		{
			if (!IsValid(InComponents[ComponentIndex]))
			{
				UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("components[%d] is None or pending kill."), ComponentIndex));
				return false;
			}
		}
		return true;
	}
}

int32 UMeshPaintScriptingSubsystem::PaintStroke(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs)
{
	if (!UE::MeshPaintingCore::Private::ValidateComponents(Components))
	{
		return 0;
	}
	if (Brush.Radius <= 0.0f)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("brush.radius must be greater than 0, got %f."), Brush.Radius));
		return 0;
	}
	if (Brush.LODIndex < 0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("brush.lod_index must not be negative, got %d."), Brush.LODIndex));
		return 0;
	}

	FMeshPaintStroke Stroke(Components, Target, Brush, LOCTEXT("PaintStrokeTransaction", "Mesh Paint Stroke"));
	Stroke.ApplyDabs(Dabs);

	const int32 NumPaintedComponents = Stroke.GetPaintedComponents().Num();
	Stroke.End();
	return NumPaintedComponents;
}

TArray<FMeshPaintTraceHit> UMeshPaintScriptingSubsystem::TraceForPaint(const TArray<UMeshComponent*>& Components, const TArray<FVector>& RayStarts, const TArray<FVector>& RayEnds) const
{
	if (!UE::MeshPaintingCore::Private::ValidateComponents(Components))
	{
		return {};
	}
	if (RayStarts.Num() != RayEnds.Num())
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("ray_starts and ray_ends must have the same length, got %d and %d."), RayStarts.Num(), RayEnds.Num()));
		return {};
	}

	return UE::MeshPaintingCore::TraceComponents(Components, RayStarts, RayEnds);
}

TArray<FMeshPaintSample> UMeshPaintScriptingSubsystem::SamplePaint(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const TArray<FVector>& Locations, float MaxDistance, int32 LODIndex) const
{
	if (!UE::MeshPaintingCore::Private::ValidateComponents(Components))
	{
		return {};
	}
	if (MaxDistance < 0.0f)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("max_distance must not be negative, got %f."), MaxDistance));
		return {};
	}
	if (LODIndex < 0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("lod_index must not be negative, got %d."), LODIndex));
		return {};
	}

	return UE::MeshPaintingCore::SampleComponents(Components, Target, Locations, MaxDistance, LODIndex);
}

int32 UMeshPaintScriptingSubsystem::AddMeshPaintTextures(const TArray<UMeshComponent*>& Components)
{
	if (!UE::MeshPaintingCore::Private::ValidateComponents(Components))
	{
		return 0;
	}

	UE::MeshPaintingCore::Private::FNestableTransaction Transaction(LOCTEXT("AddMeshPaintTexturesTransaction", "Add Mesh Paint Textures"));

	int32 NumCreated = 0;
	for (UMeshComponent* Component : Components)
	{
		if (UE::MeshPaintingCore::CreateComponentMeshPaintTexture(Cast<UStaticMeshComponent>(Component)))
		{
			++NumCreated;
		}
	}

	if (NumCreated == 0)
	{
		Transaction.Cancel();
	}
	return NumCreated;
}

#undef LOCTEXT_NAMESPACE
