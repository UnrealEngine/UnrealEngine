// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/NavigationBarStyle.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Styling/StyleColors.h"
#include "Brushes/SlateColorBrush.h"
#include "Brushes/SlateRoundedBoxBrush.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(NavigationBarStyle)

FNavigationBreadcrumbStyle::FNavigationBreadcrumbStyle()
	: NormalBrush(FSlateRoundedBoxBrush(FStyleColors::Transparent, 2.0f, FStyleColors::Transparent, 2.0f))
	, HoveredBrush(FSlateRoundedBoxBrush(FStyleColors::Header, 2.0f, FStyleColors::Header, 2.0f))
	, ActiveBrush(FSlateRoundedBoxBrush(FStyleColors::SelectInactive, 2.0f, FStyleColors::SelectInactive, 2.0f))
	, PiercedBrush(FSlateRoundedBoxBrush(FStyleColors::Transparent, 2.0f, FStyleColors::Header, 2.0f))
	, NormalForegroundColor(FStyleColors::Foreground)
	, HoveredForegroundColor(FStyleColors::ForegroundHover)
	, ActiveForegroundColor(FStyleColors::ForegroundHover)
	, NormalDirectoryColor(FStyleColors::Hover2)
	, HoveredDirectoryColor(FStyleColors::Foreground)
	, ActiveDirectoryColor(FStyleColors::Hover2)
	, PiercedNormalStepBrush(FSlateRoundedBoxBrush(FStyleColors::Transparent, 2.0f))
	, PiercedHoveredStepBrush(FSlateRoundedBoxBrush(FStyleColors::Header, 2.0f))
	, PiercedActiveStepBrush(FSlateRoundedBoxBrush(FStyleColors::SelectInactive, 2.0f))
	, PiercedNormalStepColor(FStyleColors::Foreground)
	, PiercedHoveredStepColor(FStyleColors::ForegroundHover)
	, PiercedActiveStepColor(FStyleColors::ForegroundHover)
{
}

const FName FNavigationBarStyle::TypeName(TEXT("FNavigationBarStyle"));

FNavigationBarStyle::FNavigationBarStyle()
	: BackgroundBrush(FSlateColorBrush(FStyleColors::Background))
	, IconSize(16.0f, 16.0f)
	// Inactive sub-scopes are the same color as the background of a selected crumb. The active one stands out from them.
	, SubScopeColor(FStyleColors::Secondary)
	, ActiveSubScopeColor(FStyleColors::Hover)
{
	SelectedCrumb
		.SetNormalBrush(FSlateRoundedBoxBrush(FStyleColors::Secondary, 2.0f, FStyleColors::Secondary, 2.0f))
		.SetHoveredBrush(FSlateRoundedBoxBrush(FStyleColors::Hover, 2.0f, FStyleColors::Hover, 2.0f))
		.SetActiveBrush(FSlateRoundedBoxBrush(FStyleColors::Secondary, 2.0f, FStyleColors::Secondary, 2.0f))
		.SetPiercedBrush(FSlateRoundedBoxBrush(FStyleColors::Transparent, 2.0f, FStyleColors::Secondary, 2.0f))
		.SetNormalForegroundColor(FStyleColors::ForegroundHover)
		.SetHoveredForegroundColor(FStyleColors::ForegroundHover)
		.SetActiveForegroundColor(FStyleColors::ForegroundHover)
		.SetNormalDirectoryColor(FStyleColors::Foreground)
		.SetHoveredDirectoryColor(FStyleColors::Foreground)
		.SetActiveDirectoryColor(FStyleColors::Foreground)
		.SetPiercedNormalStepBrush(FSlateRoundedBoxBrush(FStyleColors::Transparent, 2.0f))
		.SetPiercedHoveredStepBrush(FSlateRoundedBoxBrush(FStyleColors::Secondary, 2.0f))
		.SetPiercedActiveStepBrush(FSlateRoundedBoxBrush(FStyleColors::Secondary, 2.0f))
		.SetPiercedNormalStepColor(FStyleColors::ForegroundHover)
		.SetPiercedHoveredStepColor(FStyleColors::ForegroundHover)
		.SetPiercedActiveStepColor(FStyleColors::ForegroundHover);

	FTextBlockStyle TextStyle = FTextBlockStyle::GetDefault();
	TextStyle.ColorAndOpacity = FSlateColor::UseForeground();
	
	NameText = TextStyle;
	DirectoryText = TextStyle;
	
	TextStyle.ColorAndOpacity = FSlateColor(EStyleColor::Foreground);
	DelimiterText = TextStyle;
}

void FNavigationBarStyle::GetResources(TArray<const FSlateBrush*>& OutBrushes) const
{
	OutBrushes.Add(&BackgroundBrush);
	OutBrushes.Add(&BackwardHistoryBrush);
	OutBrushes.Add(&ForwardHistoryBrush);
	HistoryButtonStyle.GetResources(OutBrushes);
	OutBrushes.Add(&NavigationJumpBrush);
	
	NameText.GetResources(OutBrushes);
	DirectoryText.GetResources(OutBrushes);
	DelimiterText.GetResources(OutBrushes);

	NormalCrumb.GetResources(OutBrushes);
	SelectedCrumb.GetResources(OutBrushes);
}

const FNavigationBarStyle& FNavigationBarStyle::GetDefault()
{
	static FNavigationBarStyle Default;
	return Default;
}
