// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TattooBuilder/CharacterTattooBuilderState.h"

#include "Algo/Find.h"
#include "Algo/IndexOf.h"
#include "Containers/Set.h"
#include "Engine/Texture2D.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterTattooBuilderState)

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderState"

namespace UE::CharacterEditState::Tattoo::Private
{
	bool IsFinite(const FVector2D& InValue)
	{
		return FMath::IsFinite(InValue.X) && FMath::IsFinite(InValue.Y);
	}

	bool IsFinite(const FVector& InValue)
	{
		return FMath::IsFinite(InValue.X) && FMath::IsFinite(InValue.Y) && FMath::IsFinite(InValue.Z);
	}
}

bool FCharacterTattooBuilderLayer::Contributes() const
{
	return bVisible && Opacity > 0.f && Artwork != nullptr;
}

bool FCharacterTattooBuilderLayer::Validate(FText& OutError) const
{
	using namespace UE::CharacterEditState::Tattoo::Private;

	const FText Layer = Describe();
	if (!Id.IsValid())
	{
		OutError = FText::Format(LOCTEXT("InvalidId", "Layer {0} has no valid Id."), Layer);
		return false;
	}
	if (!FMath::IsFinite(Opacity) || Opacity < 0.f || Opacity > 1.f)
	{
		OutError = FText::Format(LOCTEXT("BadOpacity", "Opacity {1} of layer {0} must be between 0 and 1."), Layer, FText::AsNumber(Opacity));
		return false;
	}

	if (Kind == ECharacterTattooBuilderLayerKind::UV)
	{
		if (UV.Surface.IsNone())
		{
			OutError = FText::Format(LOCTEXT("NoSurface", "UV layer {0} has no surface."), Layer);
			return false;
		}
		if (!IsFinite(UV.Center) || !IsFinite(UV.Size) || !FMath::IsFinite(UV.RotationDegrees))
		{
			OutError = FText::Format(LOCTEXT("NonFiniteUV", "UV placement of layer {0} has a value that is not a finite number."), Layer);
			return false;
		}
		if (UV.Size.X <= 0.0 || UV.Size.Y <= 0.0)
		{
			OutError = FText::Format(LOCTEXT("NonPositiveSize", "Size ({1}, {2}) of layer {0} must be greater than 0."), Layer,
				FText::AsNumber(UV.Size.X), FText::AsNumber(UV.Size.Y));
			return false;
		}
	}
	else
	{
		const FCharacterTattooBuilderSurfaceAnchor& Anchor = Stamp.Anchor;
		if (Anchor.Surface.IsNone() || Anchor.Triangle < 0)
		{
			OutError = FText::Format(LOCTEXT("NoAnchor", "Stamp layer {0} has no anchor (surface and triangle)."), Layer);
			return false;
		}
		if (!IsFinite(Stamp.SizeCm) || !FMath::IsFinite(Stamp.DepthCm) || !FMath::IsFinite(Stamp.RotationDegrees) || !FMath::IsFinite(Stamp.MinFacing)
			|| !IsFinite(Anchor.Barycentric) || !IsFinite(Anchor.Right) || !IsFinite(Anchor.Up) || !IsFinite(Anchor.Normal))
		{
			OutError = FText::Format(LOCTEXT("NonFiniteStamp", "Stamp of layer {0} has a value that is not a finite number."), Layer);
			return false;
		}
		if (Stamp.SizeCm.X <= 0.0 || Stamp.SizeCm.Y <= 0.0 || Stamp.DepthCm <= 0.f)
		{
			OutError = FText::Format(LOCTEXT("NonPositiveStamp", "Stamp size and depth of layer {0} must be greater than 0."), Layer);
			return false;
		}
	}

	return true;
}

FText FCharacterTattooBuilderLayer::Describe() const
{
	return FText::Format(LOCTEXT("LayerLabel", "'{0}' ({1}...)"), FText::FromString(Name),
		FText::FromString(Id.ToString(EGuidFormats::Digits).Left(8)));
}

bool FCharacterTattooBuilderState::IsEmpty() const
{
	return Layers.IsEmpty();
}

const FCharacterTattooBuilderLayer* FCharacterTattooBuilderState::FindLayer(const FGuid& InId) const
{
	return Algo::FindBy(Layers, InId, &FCharacterTattooBuilderLayer::Id);
}

FCharacterTattooBuilderLayer* FCharacterTattooBuilderState::FindLayer(const FGuid& InId)
{
	return Algo::FindBy(Layers, InId, &FCharacterTattooBuilderLayer::Id);
}

int32 FCharacterTattooBuilderState::IndexOfLayer(const FGuid& InId) const
{
	return Algo::IndexOfBy(Layers, InId, &FCharacterTattooBuilderLayer::Id);
}

bool FCharacterTattooBuilderState::Validate(FText& OutError) const
{
	TSet<FGuid> SeenIds;
	SeenIds.Reserve(Layers.Num());
	for (const FCharacterTattooBuilderLayer& Layer : Layers)
	{
		if (!Layer.Validate(OutError))
		{
			return false;
		}

		bool bAlreadySeen = false;
		SeenIds.Add(Layer.Id, &bAlreadySeen);
		if (bAlreadySeen)
		{
			OutError = FText::Format(LOCTEXT("DuplicateId", "Layer {0} has the same Id as another layer; every layer needs its own Id."), Layer.Describe());
			return false;
		}
	}

	OutError = FText::GetEmpty();
	return true;
}

FString FCharacterTattooBuilderState::ToString() const
{
	TStringBuilder<512> Builder;
	Builder.Appendf(TEXT("TattooBuilderState, %d layer(s)"), Layers.Num());
	for (int32 Index = 0; Index < Layers.Num(); ++Index)
	{
		const FCharacterTattooBuilderLayer& Layer = Layers[Index];
		Builder.Appendf(TEXT("%s [%d] '%s' %s"), Index == 0 ? TEXT(":") : TEXT(";"), Index, *Layer.Name, *Layer.Id.ToString(EGuidFormats::Short));
		if (Layer.Kind == ECharacterTattooBuilderLayerKind::UV)
		{
			Builder.Appendf(TEXT(" uv %s c(%.3f, %.3f) s(%.3f, %.3f) r%.1f"), *Layer.UV.Surface.ToString(),
				Layer.UV.Center.X, Layer.UV.Center.Y, Layer.UV.Size.X, Layer.UV.Size.Y, Layer.UV.RotationDegrees);
		}
		else
		{
			Builder.Appendf(TEXT(" stamp %s t%d s(%.1f, %.1f)cm r%.1f"), *Layer.Stamp.Anchor.Surface.ToString(), Layer.Stamp.Anchor.Triangle,
				Layer.Stamp.SizeCm.X, Layer.Stamp.SizeCm.Y, Layer.Stamp.RotationDegrees);
		}
		Builder.Appendf(TEXT(" o%.2f%s %s"), Layer.Opacity, Layer.bVisible ? TEXT("") : TEXT(" hidden"), *GetNameSafe(Layer.Artwork));
	}
	return Builder.ToString();
}

#undef LOCTEXT_NAMESPACE
