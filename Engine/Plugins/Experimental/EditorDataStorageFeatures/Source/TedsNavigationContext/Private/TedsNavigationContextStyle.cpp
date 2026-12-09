// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TedsNavigationContextStyle.h"

#include "Styling/AppStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Widgets/NavigationBarStyle.h"
#include "Widgets/SlidingPanelAreaStyle.h"

namespace UE::Editor::DataStorage::NavigationContext
{

TSharedPtr<FSlateStyleSet> FTedsNavigationContextStyle::StyleInstance = nullptr;

// Key the navigation bar style is registered under within the style set.
static const FName NavigationBarStyleName(TEXT("NavigationBar"));

// Key the large variant of the navigation bar style is registered under within the style set.
static const FName LargeNavigationBarStyleName(TEXT("NavigationBar.Large"));

// Key the navigation content's sliding panel area style is registered under within the style set.
static const FName NavigationContentPanelsStyleName(TEXT("NavigationContent.Panels"));

void FTedsNavigationContextStyle::Initialize()
{
	if (!StyleInstance.IsValid())
	{
		StyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
	}
}

void FTedsNavigationContextStyle::Shutdown()
{
	if (StyleInstance.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
		ensure(StyleInstance.IsUnique());
		StyleInstance.Reset();
	}
}

FName FTedsNavigationContextStyle::GetStyleSetName()
{
	static const FName StyleSetName(TEXT("TedsNavigationContextStyle"));
	return StyleSetName;
}

const ISlateStyle& FTedsNavigationContextStyle::Get()
{
	check(StyleInstance.IsValid());
	return *StyleInstance;
}

const FNavigationBarStyle& FTedsNavigationContextStyle::GetNavigationBarStyle()
{
	return Get().GetWidgetStyle<FNavigationBarStyle>(NavigationBarStyleName);
}

const FNavigationBarStyle& FTedsNavigationContextStyle::GetLargeNavigationBarStyle()
{
	return Get().GetWidgetStyle<FNavigationBarStyle>(LargeNavigationBarStyleName);
}

const FSlidingPanelAreaStyle& FTedsNavigationContextStyle::GetNavigationContentPanelsStyle()
{
	return Get().GetWidgetStyle<FSlidingPanelAreaStyle>(NavigationContentPanelsStyleName);
}

TSharedRef<FSlateStyleSet> FTedsNavigationContextStyle::Create()
{
	TSharedRef<FSlateStyleSet> Style = MakeShareable(new FSlateStyleSet(GetStyleSetName()));

	FNavigationBarStyle NavigationBarStyle = FNavigationBarStyle::GetDefault();
	NavigationBarStyle
		.SetBackwardHistoryBrush(*FAppStyle::Get().GetBrush("Icons.ArrowLeft"))
		.SetForwardHistoryBrush(*FAppStyle::Get().GetBrush("Icons.ArrowRight"))
		.SetHistoryButtonStyle(FAppStyle::Get().GetWidgetStyle<FButtonStyle>("SimpleButton"))
		.SetNavigationJumpBrush(*FAppStyle::Get().GetBrush("Icons.ChevronRight"));

	Style->Set(NavigationBarStyleName, NavigationBarStyle);

	// The icons are vectors, so they stay sharp at any size.
	FNavigationBarStyle LargeNavigationBarStyle = NavigationBarStyle;
	LargeNavigationBarStyle.SetIconSize(FVector2D(20.0f, 20.0f));
	for (FTextBlockStyle* TextStyle : { &LargeNavigationBarStyle.NameText, &LargeNavigationBarStyle.DirectoryText, &LargeNavigationBarStyle.DelimiterText })
	{
		TextStyle->Font.Size += 2.0f;
	}

	Style->Set(LargeNavigationBarStyleName, LargeNavigationBarStyle);

	Style->Set(NavigationContentPanelsStyleName, FSlidingPanelAreaStyle::GetDefault());

	return Style;
}

} // namespace UE::Editor::DataStorage::NavigationContext
