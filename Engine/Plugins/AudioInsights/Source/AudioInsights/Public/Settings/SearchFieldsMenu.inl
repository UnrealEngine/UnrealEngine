// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Styling/AppStyle.h"
#include "Textures/SlateIcon.h"
#include "Widgets/Input/SComboButton.h"

namespace UE::Audio::Insights
{
	template<typename T>
	inline void FSearchFieldsMenu<T>::BuildMenuContent(FMenuBuilder& OutMenuBuilder)
	{
		OutMenuBuilder.AddMenuEntry
		(
			NSLOCTEXT("AudioInsights", "SearchFieldsMenu_ResetFilters", "Reset Filters"),
			NSLOCTEXT("AudioInsights", "SearchFieldsMenu_ResetFiltersTooltip", "Re-enable all search fields"),
			FSlateIcon(FAppStyle::Get().GetStyleSetName(), "PropertyWindow.DiffersFromDefault"),
			FUIAction
			(
				FExecuteAction::CreateSP(this, &FSearchFieldsMenu::ResetFields),
				FCanExecuteAction::CreateSP(this, &FSearchFieldsMenu::CanResetFields)
			),
			NAME_None,
			EUserInterfaceActionType::Button
		);

		OutMenuBuilder.AddMenuSeparator();

		for (const auto& [Label, Member] : Fields)
		{
			OutMenuBuilder.AddMenuEntry
			(
				Label,
				FText::GetEmpty(),
				FSlateIcon(),
				FUIAction
				(
					FExecuteAction::CreateSP(this, &FSearchFieldsMenu::ToggleField, Member),
					FCanExecuteAction(),
					FGetActionCheckState::CreateSP(this, &FSearchFieldsMenu::GetFieldCheckState, Member)
				),
				NAME_None,
				EUserInterfaceActionType::ToggleButton
			);
		}
	}

	template<typename T>
	inline TSharedRef<SWidget> FSearchFieldsMenu<T>::MakeComboButton()
	{
		return SNew(SComboButton)
			.ComboButtonStyle(&FAppStyle::Get().GetWidgetStyle<FComboButtonStyle>("SimpleComboButton"))
			.OnGetMenuContent_Lambda([this]() -> TSharedRef<SWidget>
			{
				constexpr bool bShouldCloseWindowAfterMenuSelection = false;
				FMenuBuilder MenuBuilder(bShouldCloseWindowAfterMenuSelection, nullptr);
				BuildMenuContent(MenuBuilder);

				return MenuBuilder.MakeWidget();
			})
			.HasDownArrow(true)
			.ToolTipText(NSLOCTEXT("AudioInsights", "SearchFieldsMenu_TooltipText", "Select which fields the search filters by"));
	}
}
