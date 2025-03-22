// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolIconCustomization.h"
#include "Delegates/Delegate.h"
#include "Delegates/DelegateCombinations.h"
#include "Templates/SharedPointer.h"

class UClass;

namespace UE::Sequencer::NavigationTool
{

DECLARE_DELEGATE_RetVal_OneParam(FSlateIcon /*OutIconForItem*/, FOnGetOverriddenObjectIcon, TSharedPtr<const FNavigationToolItem> /*InItemToCustomize*/)

class FNavigationToolObjectIconCustomization : public INavigationToolIconCustomization
{
public:
	SEQUENCER_API FNavigationToolObjectIconCustomization(const UClass* InSupportedClass);

	SEQUENCER_API void SetOverriddenIcon(const FOnGetOverriddenObjectIcon& InOverriddenIcon);

private:
	//~ Begin INavigationToolIconCustomization
	SEQUENCER_API virtual FName GetToolItemIdentifier() const override;
	SEQUENCER_API virtual bool HasOverrideIcon(TSharedPtr<const FNavigationToolItem> InToolItem) const override;
	SEQUENCER_API virtual FSlateIcon GetOverrideIcon(TSharedPtr<const FNavigationToolItem> InToolItem) const override;
	//~ End INavigationToolIconCustomization

	FName SupportedClassName;

	FOnGetOverriddenObjectIcon OnGetOverriddenIcon;
};

}
