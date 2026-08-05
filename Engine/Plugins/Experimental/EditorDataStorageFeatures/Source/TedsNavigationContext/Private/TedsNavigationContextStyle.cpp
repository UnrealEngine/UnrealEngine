// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsNavigationContextStyle.h"

#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Widgets/NavigationBarStyle.h"

namespace UE::Editor::DataStorage::NavigationContext
{

TSharedPtr<FSlateStyleSet> FTedsNavigationContextStyle::StyleInstance = nullptr;

// Key the navigation bar style is registered under within the style set.
static const FName NavigationBarStyleName(TEXT("NavigationBar"));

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

TSharedRef<FSlateStyleSet> FTedsNavigationContextStyle::Create()
{
	TSharedRef<FSlateStyleSet> Style = MakeShareable(new FSlateStyleSet(GetStyleSetName()));

	// The navigation bar style seeds its own reasonable defaults (procedural rounded-box brushes),
	// so register those. This is the seam where the brushes could later be swapped for image assets.
	Style->Set(NavigationBarStyleName, FNavigationBarStyle::GetDefault());

	return Style;
}

} // namespace UE::Editor::DataStorage::NavigationContext
