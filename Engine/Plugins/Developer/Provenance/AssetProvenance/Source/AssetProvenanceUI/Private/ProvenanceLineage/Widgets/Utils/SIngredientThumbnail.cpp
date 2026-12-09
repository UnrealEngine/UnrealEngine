// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceLineage/Widgets/Utils/SIngredientThumbnail.h"

#include "Brushes/SlateDynamicImageBrush.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Internationalization/Internationalization.h"
#include "Misc/Guid.h"
#include "Provenance/Data/Generic/ManifestThumbnail.h"
#include "ProvenanceStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ProvenanceLineage"

namespace UE::AssetProvenanceUI::SIngredientThumbnailDetail
{
/** @return A brush holding InThumbnail decoded, or null if it cannot be decoded. */
static TSharedPtr<FSlateDynamicImageBrush> MakeBrush(const AssetProvenance::FManifestThumbnail& InThumbnail)
{
	FImage Image;
	if (InThumbnail.Image.IsEmpty() || !FImageUtils::DecompressImage(InThumbnail.Image.GetData(), InThumbnail.Image.Num(), Image))
	{
		return nullptr;
	}

	Image.ChangeFormat(ERawImageFormat::BGRA8, EGammaSpace::sRGB);
	if (Image.SizeX <= 0 || Image.SizeY <= 0 || Image.RawData.Num() > MAX_int32)
	{
		return nullptr;
	}

	const TArray<uint8> Pixels(Image.RawData.GetData(), static_cast<int32>(Image.RawData.Num()));

	// The renderer keys dynamic images by name, so each tile needs one of its own.
	const FName ResourceName(*FString::Printf(TEXT("ProvenanceThumbnail_%s"), *FGuid::NewGuid().ToString()));
	const FVector2f ImageSize(static_cast<float>(Image.SizeX), static_cast<float>(Image.SizeY));
	return FSlateDynamicImageBrush::CreateWithImageData(ResourceName, ImageSize, Pixels);
}
}

namespace UE::AssetProvenanceUI
{
void SIngredientThumbnail::Construct(const FArguments& InArgs, const TSharedPtr<const AssetProvenance::FManifestThumbnail>& InThumbnail)
{
	const FProvenanceStyle& Style = FProvenanceStyle::Get();
	const float Size = Style.GetFloat("ProvenanceLineage.Ingredient.ThumbnailSize");

	Brush = InThumbnail ? SIngredientThumbnailDetail::MakeBrush(*InThumbnail) : nullptr;

	const TSharedRef<SWidget> Content = Brush
		? StaticCastSharedRef<SWidget>(
			SNew(SScaleBox)
			.Stretch(EStretch::ScaleToFit)
			[
				SNew(SImage)
				.Image(Brush.Get())
			])
		: StaticCastSharedRef<SWidget>(
			SNew(STextBlock)
			.Text(LOCTEXT("NoThumbnail", "No image"))
			.Font(Style.GetFontStyle("ProvenanceLineage.Ingredient.PlaceholderFont"))
			.ColorAndOpacity(Style.GetSlateColor("SubduedText.Color")));

	ChildSlot
	[
		SNew(SBox)
		.WidthOverride(Size)
		.HeightOverride(Size)
		[
			SNew(SBorder)
			.BorderImage(Style.GetBrush("ProvenanceLineage.Ingredient.ThumbnailBackground"))
			.Padding(0.0f)
			// Fill for the image, so the scale box gets the whole tile and enlarges small images too.
			.HAlign(Brush ? HAlign_Fill : HAlign_Center)
			.VAlign(Brush ? VAlign_Fill : VAlign_Center)
			[
				Content
			]
		]
	];
}
}

#undef LOCTEXT_NAMESPACE
