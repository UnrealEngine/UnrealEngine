// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPaintScriptingSubsystem.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Kismet/KismetSystemLibrary.h"
#include "MeshPaintTextureData.h"
#include "MeshPaintStrokeUtils.h"
#include "MeshPaintTextureAssets.h"
#include "MeshPaintWorldChannelStroke.h"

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
		if (InBrush.Strength < 0.0f || InBrush.Strength > 1.0f)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("brush.strength must be from 0 to 1, got %f."), InBrush.Strength));
			return false;
		}
		if (InBrush.Flow < 0.0f || InBrush.Flow > 1.0f)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("brush.flow must be from 0 to 1, got %f."), InBrush.Flow));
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

	/** Raises, and returns false, if the texture is null or can't be painted. */
	static bool ValidatePaintableTexture(UTexture2D const* InTexture)
	{
		if (!IsValid(InTexture))
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("texture is None."));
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

	/**
	 * Raises, and returns false, if the texture arguments don't suit the target: a TextureAsset target needs a paintable
	 * texture and a UV channel that isn't negative, the other targets take no texture.
	 */
	static bool ValidateTextureArguments(const EMeshPaintStrokeTarget InTarget, UTexture2D const* InTexture, const int32 InUVChannel)
	{
		if (InTarget != EMeshPaintStrokeTarget::TextureAsset)
		{
			if (InTexture != nullptr)
			{
				UKismetSystemLibrary::RaiseScriptError(TEXT("texture is only used by the TEXTURE_ASSET target."));
				return false;
			}
			return true;
		}
		if (!ValidatePaintableTexture(InTexture))
		{
			return false;
		}
		if (InUVChannel < 0)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("uv_channel must not be negative, got %d."), InUVChannel));
			return false;
		}
		return true;
	}

	/** Raises, and returns false, if the world channel has no paintable texture or an empty clamp rect. */
	static bool ValidateWorldChannel(FMeshPaintWorldChannelTarget const& InChannel)
	{
		if (!ValidatePaintableTexture(InChannel.Texture))
		{
			return false;
		}
		if (InChannel.UVToWorldScale.X == 0.0 || InChannel.UVToWorldScale.Y == 0.0)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("channel.uv_to_world_scale must not be 0 on either axis, got %s."), *InChannel.UVToWorldScale.ToString()));
			return false;
		}
		if (InChannel.ClampUVMin.X >= InChannel.ClampUVMax.X || InChannel.ClampUVMin.Y >= InChannel.ClampUVMax.Y)
		{
			UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("channel.clamp_uv_min must be below channel.clamp_uv_max on both axes, got %s and %s."), *InChannel.ClampUVMin.ToString(), *InChannel.ClampUVMax.ToString()));
			return false;
		}
		return true;
	}

	/** Raises, and returns false, if the world channel writes no color channel, so painting it can change nothing. */
	static bool ValidateWorldChannelWrites(FMeshPaintWorldChannelTarget const& InChannel)
	{
		if (!InChannel.bWriteRed && !InChannel.bWriteGreen && !InChannel.bWriteBlue && !InChannel.bWriteAlpha)
		{
			UKismetSystemLibrary::RaiseScriptError(TEXT("channel writes no color channel, set one of write_red, write_green, write_blue or write_alpha."));
			return false;
		}
		return true;
	}

	static FMeshPaintWorldChannelMapping MakeWorldChannelMapping(FMeshPaintWorldChannelTarget const& InChannel)
	{
		FMeshPaintWorldChannelMapping Mapping;
		Mapping.UVToWorldScale = InChannel.UVToWorldScale;
		Mapping.WorldToUVBias = InChannel.WorldToUVBias;
		Mapping.ClampUVMin = InChannel.ClampUVMin;
		Mapping.ClampUVMax = InChannel.ClampUVMax;
		Mapping.bWriteRed = InChannel.bWriteRed;
		Mapping.bWriteGreen = InChannel.bWriteGreen;
		Mapping.bWriteBlue = InChannel.bWriteBlue;
		Mapping.bWriteAlpha = InChannel.bWriteAlpha;
		return Mapping;
	}

	static FText const& GetDescriptionOr(FText const& InDescription, FText const& InDefault)
	{
		return InDescription.IsEmpty() ? InDefault : InDescription;
	}

	/** A stroke on the target, or null after raising a script error if an argument is invalid. */
	static TUniquePtr<FMeshPaintStroke> BeginStroke(TConstArrayView<UMeshComponent*> InComponents, const EMeshPaintStrokeTarget InTarget, FMeshPaintBrush const& InBrush, UTexture2D* InTexture, const int32 InUVChannel, FText const& InDescription)
	{
		if (!ValidateComponents(InComponents) || !ValidateBrush(InBrush) || !ValidateTextureArguments(InTarget, InTexture, InUVChannel))
		{
			return nullptr;
		}
		if (InTarget == EMeshPaintStrokeTarget::TextureAsset)
		{
			FMeshPaintTextureTarget TextureTarget;
			TextureTarget.Texture = InTexture;
			TextureTarget.UVChannel = InUVChannel;
			return MakeUnique<FMeshPaintStroke>(InComponents, TextureTarget, InBrush, InDescription);
		}
		return MakeUnique<FMeshPaintStroke>(InComponents, InTarget, InBrush, InDescription);
	}

	/** Ends the stroke and returns the number of components it painted. */
	static int32 EndStroke(FMeshPaintStroke& InOutStroke)
	{
		const int32 NumPaintedComponents = InOutStroke.GetPaintedComponents().Num();
		InOutStroke.End();
		return NumPaintedComponents;
	}

	/** Ends a world channel stroke and returns whether a texel took paint. */
	static bool EndWorldChannelStroke(FMeshPaintWorldChannelStroke& InOutStroke)
	{
		const bool bChanged = InOutStroke.HasChanges();
		InOutStroke.End();
		return bChanged;
	}
}

int32 UMeshPaintScriptingSubsystem::PaintStroke(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs, UTexture2D* Texture, int32 UVChannel, const FText& Description)
{
	using namespace UE::MeshPaintingCore::Private;

	const TUniquePtr<FMeshPaintStroke> Stroke = BeginStroke(Components, Target, Brush, Texture, UVChannel, GetDescriptionOr(Description, LOCTEXT("PaintStrokeTransaction", "Mesh Paint Stroke")));
	if (!Stroke.IsValid())
	{
		return 0;
	}
	Stroke->ApplyDabs(Dabs);
	return EndStroke(*Stroke);
}

int32 UMeshPaintScriptingSubsystem::Fill(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const FMeshPaintBrush& Brush, UTexture2D* Texture, int32 UVChannel, const FText& Description)
{
	using namespace UE::MeshPaintingCore::Private;

	const TUniquePtr<FMeshPaintStroke> Stroke = BeginStroke(Components, Target, Brush, Texture, UVChannel, GetDescriptionOr(Description, LOCTEXT("FillTransaction", "Mesh Paint Fill")));
	if (!Stroke.IsValid())
	{
		return 0;
	}
	Stroke->Fill();
	return EndStroke(*Stroke);
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
int32 UMeshPaintScriptingSubsystem::PaintTextureStroke(const TArray<UMeshComponent*>& Components, UTexture2D* Texture, int32 UVChannel, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs)
{
	return PaintStroke(Components, EMeshPaintStrokeTarget::TextureAsset, Brush, Dabs, Texture, UVChannel);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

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

TArray<FMeshPaintSample> UMeshPaintScriptingSubsystem::SamplePaint(const TArray<UMeshComponent*>& Components, EMeshPaintStrokeTarget Target, const TArray<FVector>& Locations, float MaxDistance, int32 LODIndex, UTexture2D* Texture, int32 UVChannel) const
{
	using namespace UE::MeshPaintingCore::Private;

	if (!ValidateComponents(Components) || !ValidateMaxDistance(MaxDistance) || !ValidateTextureArguments(Target, Texture, UVChannel))
	{
		return {};
	}
	if (LODIndex < 0)
	{
		UKismetSystemLibrary::RaiseScriptError(FString::Printf(TEXT("lod_index must not be negative, got %d."), LODIndex));
		return {};
	}

	if (Target == EMeshPaintStrokeTarget::TextureAsset)
	{
		FMeshPaintTextureTarget TextureTarget;
		TextureTarget.Texture = Texture;
		TextureTarget.UVChannel = UVChannel;
		return UE::MeshPaintingCore::SampleComponents(Components, TextureTarget, Locations, MaxDistance);
	}
	return UE::MeshPaintingCore::SampleComponents(Components, Target, Locations, MaxDistance, LODIndex);
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
TArray<FMeshPaintSample> UMeshPaintScriptingSubsystem::SampleTexturePaint(const TArray<UMeshComponent*>& Components, UTexture2D* Texture, int32 UVChannel, const TArray<FVector>& Locations, float MaxDistance) const
{
	return SamplePaint(Components, EMeshPaintStrokeTarget::TextureAsset, Locations, MaxDistance, 0, Texture, UVChannel);
}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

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

bool UMeshPaintScriptingSubsystem::PaintWorldChannelStroke(const FMeshPaintWorldChannelTarget& Channel, const FMeshPaintBrush& Brush, const TArray<FMeshPaintDab>& Dabs, bool bSmooth, const FText& Description)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Private;

	if (!ValidateWorldChannel(Channel) || !ValidateWorldChannelWrites(Channel) || !ValidateBrush(Brush))
	{
		return false;
	}

	FMeshPaintWorldChannelStroke Stroke(Channel.Texture, MakeWorldChannelMapping(Channel), Brush, GetDescriptionOr(Description, LOCTEXT("PaintWorldChannelTransaction", "Paint World Channel")), nullptr);
	Stroke.ApplyDabs(Dabs, bSmooth ? EMeshPaintWorldChannelOp::Smooth : EMeshPaintWorldChannelOp::Paint);
	return EndWorldChannelStroke(Stroke);
}

bool UMeshPaintScriptingSubsystem::FillWorldChannel(const FMeshPaintWorldChannelTarget& Channel, float Value, const FText& Description)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Private;

	if (!ValidateWorldChannel(Channel) || !ValidateWorldChannelWrites(Channel))
	{
		return false;
	}

	FMeshPaintWorldChannelStroke Stroke(Channel.Texture, MakeWorldChannelMapping(Channel), FMeshPaintBrush(), GetDescriptionOr(Description, LOCTEXT("FillWorldChannelTransaction", "Fill World Channel")), nullptr);
	Stroke.Fill(Value);
	return EndWorldChannelStroke(Stroke);
}

bool UMeshPaintScriptingSubsystem::SmoothWorldChannel(const FMeshPaintWorldChannelTarget& Channel, const FMeshPaintBrush& Brush, const FText& Description)
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Private;

	if (!ValidateWorldChannel(Channel) || !ValidateWorldChannelWrites(Channel) || !ValidateBrush(Brush))
	{
		return false;
	}

	FMeshPaintWorldChannelStroke Stroke(Channel.Texture, MakeWorldChannelMapping(Channel), Brush, GetDescriptionOr(Description, LOCTEXT("SmoothWorldChannelTransaction", "Smooth World Channel")), nullptr);
	Stroke.SmoothFill();
	return EndWorldChannelStroke(Stroke);
}

TArray<FMeshPaintSample> UMeshPaintScriptingSubsystem::SampleWorldChannel(const FMeshPaintWorldChannelTarget& Channel, const TArray<FVector>& Locations) const
{
	using namespace UE::MeshPaintingCore;
	using namespace UE::MeshPaintingCore::Private;

	if (!ValidateWorldChannel(Channel))
	{
		return {};
	}

	// A stroke that is never ended reads the texture and changes nothing.
	const FMeshPaintWorldChannelStroke Reader(Channel.Texture, MakeWorldChannelMapping(Channel), FMeshPaintBrush(), FText::GetEmpty(), nullptr);
	TArray<FMeshPaintSample> Samples;
	Samples.Reserve(Locations.Num());
	for (FVector const& Location : Locations)
	{
		FMeshPaintSample& Sample = Samples.AddDefaulted_GetRef();
		Sample.Location = Location;
		Sample.bValid = Reader.IsInClampRect(Location);
		if (Sample.bValid)
		{
			Sample.Color = FLinearColor(Reader.Sample(Location, 0), Reader.Sample(Location, 1), Reader.Sample(Location, 2), Reader.Sample(Location, 3));
		}
	}
	return Samples;
}

#undef LOCTEXT_NAMESPACE
