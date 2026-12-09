// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ProvenanceStyle.h"

#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/SlateFontInfo.h"
#include "Layout/Margin.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateColor.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleColors.h"

namespace UE::AssetProvenanceUI::ProvenanceStyleDetail
{
static void RegisterSharedStyle(FSlateStyleSet& InStyle)
{
	InStyle.Set("SubduedText.Color", FSlateColor::UseSubduedForeground());
}

static void RegisterLineageStyle(FSlateStyleSet& InStyle)
{
	InStyle.Set("ProvenanceLineage.WindowSize", FVector2f(800.0f, 600.0f));
	InStyle.Set("ProvenanceLineage.Background", new FSlateColorBrush(FStyleColors::Background));
	InStyle.Set("ProvenanceLineage.HeaderFont", FCoreStyle::GetDefaultFontStyle("Bold", 12));
	InStyle.Set("ProvenanceLineage.HeaderPadding", FMargin(4.0f, 8.0f, 4.0f, 8.0f));
	InStyle.Set("ProvenanceLineage.ManifestPadding", FMargin(0.0f, 0.0f, 0.0f, 2.0f));

	InStyle.Set("ProvenanceLineage.TimeWidth", 80.0f);

	// No right padding on either, so the header and body share their right edge and the times line up.
	InStyle.Set("ProvenanceLineage.Manifest.HeaderPadding", FMargin(4.0f, 2.0f, 0.0f, 2.0f));
	InStyle.Set("ProvenanceLineage.Manifest.BodyPadding", FMargin(0.0f));

	InStyle.Set("ProvenanceLineage.Manifest.TimePadding", FMargin(8.0f, 0.0f, 0.0f, 0.0f));
	InStyle.Set("ProvenanceLineage.Manifest.Guide", new FSlateColorBrush(FStyleColors::InputOutline));
	InStyle.Set("ProvenanceLineage.Manifest.GuideThickness", 2.0f);
	InStyle.Set("ProvenanceLineage.Manifest.GuidePadding", FMargin(6.0f, 0.0f, 8.0f, 0.0f));
	InStyle.Set("ProvenanceLineage.Manifest.ActionListPadding", FMargin(0.0f, 6.0f, 0.0f, 0.0f));
	InStyle.Set("ProvenanceLineage.Manifest.ActionsHeaderFont", FAppStyle::GetFontStyle("BoldFont"));
	InStyle.Set("ProvenanceLineage.Manifest.ActionPadding", FMargin(0.0f, 0.0f, 0.0f, 6.0f));

	InStyle.Set("ProvenanceLineage.Action.Border", new FSlateRoundedBoxBrush(FStyleColors::Panel, 4.0f, FStyleColors::Header, 1.0f));
	InStyle.Set("ProvenanceLineage.Action.BorderPadding", FMargin(12.0f, 8.0f));
	InStyle.Set("ProvenanceLineage.Action.ColumnPadding", FMargin(0.0f, 0.0f, 12.0f, 0.0f));

	InStyle.Set("ProvenanceLineage.Action.NumberWidth", 28.0f);
	InStyle.Set("ProvenanceLineage.Action.NumberBadge", new FSlateRoundedBoxBrush(FLinearColor(0.051269f, 0.095307f, 0.158961f, 1.0f), 4.0f));
	InStyle.Set("ProvenanceLineage.Action.NumberBadgePadding", FMargin(6.0f, 1.0f));
	InStyle.Set("ProvenanceLineage.Action.NumberFont", FAppStyle::GetFontStyle("BoldFont"));

	InStyle.Set("ProvenanceLineage.Action.SummaryWidth", 220.0f);
	InStyle.Set("ProvenanceLineage.Action.TitleFont", FAppStyle::GetFontStyle("BoldFont"));

	InStyle.Set("ProvenanceLineage.Action.DetailKindFont", FCoreStyle::GetDefaultFontStyle("Regular", 8));

	InStyle.Set("ProvenanceLineage.Action.TimePadding", FMargin(8.0f, 0.0f, 0.0f, 0.0f));

	InStyle.Set("ProvenanceLineage.Action.ExpanderWidth", 20.0f);
	InStyle.Set("ProvenanceLineage.Action.IngredientListPadding", FMargin(0.0f, 8.0f, 0.0f, 0.0f));
	InStyle.Set("ProvenanceLineage.Action.IngredientPadding", FMargin(0.0f, 0.0f, 0.0f, 6.0f));

	InStyle.Set("ProvenanceLineage.Ingredient.Border", new FSlateRoundedBoxBrush(FStyleColors::Recessed, 4.0f, FStyleColors::Header, 1.0f));
	InStyle.Set("ProvenanceLineage.Ingredient.BorderPadding", FMargin(8.0f, 6.0f));
	InStyle.Set("ProvenanceLineage.Ingredient.ButtonPadding", FMargin(8.0f, 0.0f, 0.0f, 0.0f));
	InStyle.Set("ProvenanceLineage.Ingredient.ThumbnailSize", 48.0f);
	InStyle.Set("ProvenanceLineage.Ingredient.ThumbnailBackground", new FSlateRoundedBoxBrush(FStyleColors::Background, 2.0f));
	InStyle.Set("ProvenanceLineage.Ingredient.PlaceholderFont", FCoreStyle::GetDefaultFontStyle("Regular", 7));

	InStyle.Set("ProvenanceLineage.Navigation.Background", new FSlateColorBrush(FStyleColors::Panel));
	InStyle.Set("ProvenanceLineage.Navigation.Padding", FMargin(4.0f, 4.0f));
	InStyle.Set("ProvenanceLineage.Navigation.ArrowPadding", FMargin(4.0f, 2.0f));
	InStyle.Set("ProvenanceLineage.Navigation.TrailPadding", FMargin(8.0f, 0.0f, 0.0f, 0.0f));
	InStyle.Set("ProvenanceLineage.Navigation.CrumbMaxWidth", 240.0f);
}
}

namespace UE::AssetProvenanceUI
{
FProvenanceStyle& FProvenanceStyle::Get()
{
	static FProvenanceStyle Style;
	return Style;
}

FProvenanceStyle::~FProvenanceStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}

FProvenanceStyle::FProvenanceStyle()
	: FSlateStyleSet("AssetProvenanceUIStyle")
{
	ProvenanceStyleDetail::RegisterSharedStyle(*this);
	ProvenanceStyleDetail::RegisterLineageStyle(*this);

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}
}
