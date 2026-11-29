// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPaintScriptingSubsystem.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MeshPaintDataOps.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTextureAssets.h"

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

	/** Raises, and returns false, if the brush settings are out of range. */
	bool ValidateBrush(FMeshPaintBrush const& InBrush)
	{
		if (InBrush.Radius <= 0.0f)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("brush.radius must be greater than 0, got %f."), InBrush.Radius));
			return false;
		}
		if (InBrush.LODIndex < 0)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("brush.lod_index must not be negative, got %d."), InBrush.LODIndex));
			return false;
		}
		return true;
	}

	/** Raises, and returns false, if the search distance is negative. */
	bool ValidateMaxDistance(const float InMaxDistance)
	{
		if (InMaxDistance < 0.0f)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("max_distance must not be negative, got %f."), InMaxDistance));
			return false;
		}
		return true;
	}

	/** Raises, and returns false, if the texture is null or can't be painted, or the UV channel is negative. */
	bool ValidateTextureTarget(UTexture2D const* InTexture, const int32 InUVChannel)
	{
		if (!IsValid(InTexture))
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("texture is None."));
			return false;
		}
		if (InUVChannel < 0)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("uv_channel must not be negative, got %d."), InUVChannel));
			return false;
		}
		const ETextureAssetPaintSupport Support = GetTextureAssetPaintSupport(InTexture);
		if (Support != ETextureAssetPaintSupport::Paintable)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("texture can't be painted: %s"), *GetTextureAssetPaintSupportText(Support).ToString()));
			return false;
		}
		return true;
	}

	/** Returns the number of components the dabs painted. */
	int32 ApplyAndEndStroke(FMeshPaintStroke& InOutStroke, TConstArrayView<FMeshPaintDab> InDabs)
	{
		InOutStroke.ApplyDabs(InDabs);
		const int32 NumPaintedComponents = InOutStroke.GetPaintedComponents().Num();
		InOutStroke.End();
		return NumPaintedComponents;
	}
}

int32 UMeshPaintScriptingSubsystem::PaintStroke(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs)
{
	if (!UE::MeshPaintingCore::Private::ValidateComponents(Components))
	{
		return 0;
	}
	if (Target == EMeshPaintStrokeTarget::TextureAsset)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("use paint_texture_stroke for texture assets."));
		return 0;
	}
	if (!UE::MeshPaintingCore::Private::ValidateBrush(Brush))
	{
		return 0;
	}

	FMeshPaintStroke Stroke(Components, Target, Brush, LOCTEXT("PaintStrokeTransaction", "Mesh Paint Stroke"));
	return UE::MeshPaintingCore::Private::ApplyAndEndStroke(Stroke, Dabs);
}

int32 UMeshPaintScriptingSubsystem::PaintTextureStroke(const TArray<UMeshComponent*>& Components, UTexture2D* Texture, int32 UVChannel, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs)
{
	if (!UE::MeshPaintingCore::Private::ValidateComponents(Components))
	{
		return 0;
	}
	if (!UE::MeshPaintingCore::Private::ValidateBrush(Brush))
	{
		return 0;
	}
	if (!UE::MeshPaintingCore::Private::ValidateTextureTarget(Texture, UVChannel))
	{
		return 0;
	}

	FMeshPaintTextureTarget TextureTarget;
	TextureTarget.Texture = Texture;
	TextureTarget.UVChannel = UVChannel;
	FMeshPaintStroke Stroke(Components, TextureTarget, Brush, LOCTEXT("PaintTextureStrokeTransaction", "Mesh Paint Texture Stroke"));
	return UE::MeshPaintingCore::Private::ApplyAndEndStroke(Stroke, Dabs);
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
	if (Target == EMeshPaintStrokeTarget::TextureAsset)
	{
		UKismetSystemLibrary::RaiseScriptError(TEXT("use sample_texture_paint for texture assets."));
		return {};
	}
	if (!UE::MeshPaintingCore::Private::ValidateMaxDistance(MaxDistance))
	{
		return {};
	}
	if (LODIndex < 0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("lod_index must not be negative, got %d."), LODIndex));
		return {};
	}

	return UE::MeshPaintingCore::SampleComponents(Components, Target, Locations, MaxDistance, LODIndex);
}

TArray<FMeshPaintSample> UMeshPaintScriptingSubsystem::SampleTexturePaint(const TArray<UMeshComponent*>& Components, UTexture2D* Texture, int32 UVChannel, const TArray<FVector>& Locations, float MaxDistance) const
{
	if (!UE::MeshPaintingCore::Private::ValidateComponents(Components))
	{
		return {};
	}
	if (!UE::MeshPaintingCore::Private::ValidateMaxDistance(MaxDistance))
	{
		return {};
	}
	if (!UE::MeshPaintingCore::Private::ValidateTextureTarget(Texture, UVChannel))
	{
		return {};
	}

	FMeshPaintTextureTarget TextureTarget;
	TextureTarget.Texture = Texture;
	TextureTarget.UVChannel = UVChannel;
	return UE::MeshPaintingCore::SampleComponents(Components, TextureTarget, Locations, MaxDistance);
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
