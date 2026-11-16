// Copyright Epic Games, Inc. All Rights Reserved.

#include "PreviewMaterial/CharacterPreviewMaterialToolMenu.h"

#include "Framework/Commands/UIAction.h"
#include "Styling/SlateTypes.h"
#include "ToolMenus.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

#define LOCTEXT_NAMESPACE "CharacterPreviewMaterialToolMenu"

void FCharacterPreviewMaterialToolMenu::PopulateMenu(UToolMenu* InMenu, UCharacterMaterialEditTool* InTool)
{
	if (!InMenu || !InTool)
	{
		return;
	}

	FToolMenuSection& Section = InMenu->FindOrAddSection("PreviewMaterial", LOCTEXT("PreviewMaterialSectionLabel", "Preview Material"));

	const TWeakObjectPtr<UCharacterMaterialEditTool> WeakTool(InTool);
	for (const FCharacterMaterialAppearanceEntry& Appearance : InTool->GetAppearances())
	{
		const FName AppearanceKey = Appearance.Key;
		const FText AppearanceLabel = Appearance.DisplayName.IsEmpty() ? FText::FromName(AppearanceKey) : Appearance.DisplayName;

		FUIAction Action;
		Action.ExecuteAction = FExecuteAction::CreateLambda(
			[WeakTool, AppearanceKey]() -> void
			{
				// Picking the checked entry has nothing to change, so it doesn't record an undo step.
				UCharacterMaterialEditTool* PinnedTool = WeakTool.Get();
				const bool bIsAlreadyActive = PinnedTool && PinnedTool->GetActiveAppearance() == AppearanceKey && PinnedTool->GetPreviewAppearance().IsNone();
				if (PinnedTool && !bIsAlreadyActive)
				{
					PinnedTool->SetActiveAppearance(AppearanceKey);
				}
			});
		Action.GetActionCheckState = FGetActionCheckState::CreateLambda(
			[WeakTool, AppearanceKey]() -> ECheckBoxState
			{
				UCharacterMaterialEditTool* PinnedTool = WeakTool.Get();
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
