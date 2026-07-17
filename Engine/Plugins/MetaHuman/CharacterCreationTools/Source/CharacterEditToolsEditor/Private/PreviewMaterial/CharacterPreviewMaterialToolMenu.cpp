// Copyright Epic Games, Inc. All Rights Reserved.

#include "PreviewMaterial/CharacterPreviewMaterialToolMenu.h"

// CoreUObject
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

// SlateCore
#include "Styling/SlateTypes.h"

// ToolMenus
#include "ToolMenus.h"
#include "Framework/Commands/UIAction.h"

// CharacterEditTools
#include "Tools/PreviewMaterial/CharacterPreviewMaterialTool.h"

#define LOCTEXT_NAMESPACE "CharacterPreviewMaterialToolMenu"

void FCharacterPreviewMaterialToolMenu::PopulateMenu(UToolMenu* InMenu, UCharacterPreviewMaterialTool* InTool)
{
	if (!InMenu || !InTool)
	{
		return;
	}

	FToolMenuSection& Section = InMenu->FindOrAddSection("PreviewMaterial", LOCTEXT("PreviewMaterialSectionLabel", "Preview Material"));

	const TWeakObjectPtr<UCharacterPreviewMaterialTool> WeakTool(InTool);
	for (const UCharacterPreviewMaterialTool::FAppearanceEntry& Appearance : InTool->GetAppearances())
	{
		const FName AppearanceKey = Appearance.Key;
		const FText AppearanceLabel = Appearance.DisplayName.IsEmpty() ? FText::FromName(AppearanceKey) : Appearance.DisplayName;

		FUIAction Action;
		Action.ExecuteAction = FExecuteAction::CreateLambda(
			[WeakTool, AppearanceKey]() -> void
			{
				if (UCharacterPreviewMaterialTool* PinnedTool = WeakTool.Get())
				{
					PinnedTool->SetActiveAppearance(AppearanceKey);
				}
			});
		Action.GetActionCheckState = FGetActionCheckState::CreateLambda(
			[WeakTool, AppearanceKey]() -> ECheckBoxState
			{
				UCharacterPreviewMaterialTool* PinnedTool = WeakTool.Get();
				const bool bActive = PinnedTool && PinnedTool->GetActiveAppearance() == AppearanceKey;
				return bActive ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			});

		Section.AddMenuEntry(
			AppearanceKey,
			AppearanceLabel,
			FText::GetEmpty(),
			FSlateIcon(),
			Action,
			EUserInterfaceActionType::RadioButton);
	}
}

#undef LOCTEXT_NAMESPACE
