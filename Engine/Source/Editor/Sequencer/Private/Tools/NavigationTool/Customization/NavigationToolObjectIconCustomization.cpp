// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Customization/NavigationToolObjectIconCustomization.h"
#include "Textures/SlateIcon.h"
#include "Tools/NavigationTool/Items/NavigationToolObject.h"
#include "UObject/Class.h"

namespace UE::Sequencer::NavigationTool
{

FNavigationToolObjectIconCustomization::FNavigationToolObjectIconCustomization(const UClass* InSupportedClass)
{
	SupportedClassName = FName(TEXT(""));

	if (IsValid(InSupportedClass))
	{
		SupportedClassName = InSupportedClass->GetFName();
	}
}

void FNavigationToolObjectIconCustomization::SetOverriddenIcon(const FOnGetOverriddenObjectIcon& InOverriddenIcon)
{
	OnGetOverriddenIcon = InOverriddenIcon;
}

FName FNavigationToolObjectIconCustomization::GetToolItemIdentifier() const
{
	return SupportedClassName;
}

bool FNavigationToolObjectIconCustomization::HasOverrideIcon(TSharedPtr<const FNavigationToolItem> InToolItem) const
{
	/*if (const FNavigationToolObject* ObjectItem = InToolItem->CastTo<FNavigationToolObject>())
	{
		if (const UObject* Object = ObjectItem->GetObject())
		{
			if (const UObject* ObjectClass = Object->GetClass())
			{
				return ObjectClass->GetFName() == SupportedClassName;
			}
		}
	}*/

	return false;
}

FSlateIcon FNavigationToolObjectIconCustomization::GetOverrideIcon(TSharedPtr<const FNavigationToolItem> InToolItem) const
{
	if (HasOverrideIcon(InToolItem) && OnGetOverriddenIcon.IsBound())
	{
		return OnGetOverriddenIcon.Execute(InToolItem);
	}

	return FSlateIcon();
}

}
