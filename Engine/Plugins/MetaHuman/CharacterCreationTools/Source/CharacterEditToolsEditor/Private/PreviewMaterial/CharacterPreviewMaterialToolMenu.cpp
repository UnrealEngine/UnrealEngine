// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PreviewMaterial/CharacterPreviewMaterialToolMenu.h"

#include "Framework/Commands/UIAction.h"
#include "Misc/NotNull.h"
#include "Styling/SlateTypes.h"
#include "ToolMenus.h"
#include "Tools/MaterialEditing/CharacterMaterialEditTool.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

#define LOCTEXT_NAMESPACE "CharacterPreviewMaterialToolMenu"

namespace UE::CharacterPreviewMaterialToolMenu::Private
{
	/** Adds one radio entry per appearance of the tool, checked for the active one. */
	static void AddAppearanceSection(TNotNull<UToolMenu*> InMenu, TNotNull<UCharacterMaterialEditTool*> InTool)
	{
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

	/** Adds the Preview Baked toggle, enabled only while the active appearance supports baking. */
	static void AddBakeSection(TNotNull<UToolMenu*> InMenu, TNotNull<UCharacterMaterialEditTool*> InTool)
	{
		FToolMenuSection& Section = InMenu->FindOrAddSection("PreviewMaterialBaking", LOCTEXT("BakingSectionLabel", "Baking"));

		// The entry follows the active appearance, so its state is evaluated whenever the menu redraws.
		const TWeakObjectPtr<UCharacterMaterialEditTool> WeakTool(InTool);
		const auto CanBakeActiveAppearance = [WeakTool]() -> bool
		{
			const UCharacterMaterialEditTool* PinnedTool = WeakTool.Get();
			return PinnedTool && PinnedTool->CanBakeAppearance(PinnedTool->GetActiveAppearance());
		};

		// Preview Baked controls the other entries: they're disabled while it is off.
		const auto IsBakedPreviewActive = [WeakTool, CanBakeActiveAppearance]() -> bool
		{
			const UCharacterMaterialEditTool* PinnedTool = WeakTool.Get();
			return PinnedTool && PinnedTool->IsPreviewBaked() && CanBakeActiveAppearance();
		};

		FUIAction Action;
		Action.ExecuteAction = FExecuteAction::CreateLambda(
			[WeakTool]() -> void
			{
				if (UCharacterMaterialEditTool* PinnedTool = WeakTool.Get())
				{
					PinnedTool->SetPreviewBaked(!PinnedTool->IsPreviewBaked());
				}
			});
		Action.CanExecuteAction = FCanExecuteAction::CreateLambda(CanBakeActiveAppearance);

		// Shown unchecked while the appearance can't bake, though the choice is kept for appearances that can.
		Action.GetActionCheckState = FGetActionCheckState::CreateLambda(
			[IsBakedPreviewActive]() -> ECheckBoxState
			{
				return IsBakedPreviewActive() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			});

		const TAttribute<FText> ToolTip = TAttribute<FText>::CreateLambda(
			[CanBakeActiveAppearance]() -> FText
			{
				return CanBakeActiveAppearance()
					? LOCTEXT("PreviewBakedToolTip", "Preview this appearance with its materials baked.")
					: LOCTEXT("PreviewBakedUnsupportedToolTip", "This appearance has no bake configuration.");
			});

		Section.AddMenuEntry(
			"PreviewBaked",
			LOCTEXT("PreviewBakedLabel", "Preview Baked"),
			ToolTip,
			FSlateIcon(),
			Action,
			EUserInterfaceActionType::ToggleButton);

		FUIAction AutoBakeAction;
		AutoBakeAction.ExecuteAction = FExecuteAction::CreateLambda(
			[WeakTool]() -> void
			{
				if (UCharacterMaterialEditTool* PinnedTool = WeakTool.Get())
				{
					PinnedTool->SetAutoBake(!PinnedTool->IsAutoBake());
				}
			});
		AutoBakeAction.CanExecuteAction = FCanExecuteAction::CreateLambda(IsBakedPreviewActive);
		AutoBakeAction.GetActionCheckState = FGetActionCheckState::CreateLambda(
			[WeakTool]() -> ECheckBoxState
			{
				const UCharacterMaterialEditTool* PinnedTool = WeakTool.Get();
				return PinnedTool && PinnedTool->IsAutoBake() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			});

		Section.AddMenuEntry(
			"AutoBake",
			LOCTEXT("AutoBakeLabel", "Auto Bake"),
			LOCTEXT("AutoBakeToolTip", "Bake again whenever an edit is committed, while the preview is baked."),
			FSlateIcon(),
			AutoBakeAction,
			EUserInterfaceActionType::ToggleButton);

		// Auto Bake rebakes on its own, so a manual rebake is only available while it is off.
		FUIAction RebakeAction;
		RebakeAction.ExecuteAction = FExecuteAction::CreateLambda(
			[WeakTool]() -> void
			{
				if (UCharacterMaterialEditTool* PinnedTool = WeakTool.Get())
				{
					PinnedTool->RebakePreview();
				}
			});
		RebakeAction.CanExecuteAction = FCanExecuteAction::CreateLambda(
			[WeakTool, IsBakedPreviewActive]() -> bool
			{
				const UCharacterMaterialEditTool* PinnedTool = WeakTool.Get();
				return PinnedTool && !PinnedTool->IsAutoBake() && IsBakedPreviewActive();
			});

		Section.AddMenuEntry(
			"RebakePreview",
			LOCTEXT("RebakePreviewLabel", "Rebake"),
			LOCTEXT("RebakePreviewToolTip", "Bake again from the current parameters. Available while Auto Bake is off."),
			FSlateIcon(),
			RebakeAction);
	}
}

void FCharacterPreviewMaterialToolMenu::PopulateMenu(UToolMenu* InMenu, UCharacterMaterialEditTool* InTool)
{
	if (!InMenu || !InTool)
	{
		return;
	}

	UE::CharacterPreviewMaterialToolMenu::Private::AddAppearanceSection(InMenu, InTool);
	UE::CharacterPreviewMaterialToolMenu::Private::AddBakeSection(InMenu, InTool);
}

#undef LOCTEXT_NAMESPACE
