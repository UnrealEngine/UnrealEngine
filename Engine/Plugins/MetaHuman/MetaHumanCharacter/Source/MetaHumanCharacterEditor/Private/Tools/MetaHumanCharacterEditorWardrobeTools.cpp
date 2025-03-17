// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorWardrobeTools.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterInstance.h"
#include "MetaHumanCharacterEditorActorInterface.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterPalette.h"
#include "MetaHumanCharacterEditorSettings.h"
#include "Editor/EditorEngine.h"
#include "InteractiveToolManager.h"
#include "SceneManagement.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "ToolTargetManager.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

namespace UE::MetaHuman::Private
{
	FMetaHumanCharacterPaletteItem SelectedItemToPaletteItem(const FMetaHumanCharacterEditorAssetsViewSelection::FItem& InSelected)
	{
		FMetaHumanCharacterPaletteItem Item;
		Item.PrincipalAsset = InSelected.Asset;
		Item.Variation = FName(InSelected.Asset.ToString());
		Item.SlotName = InSelected.SlotName;

		return Item;
	}
}

bool UMetaHumanCharacterEditorWardrobeToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorWardrobeToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	switch (ToolType)
	{
		case EMetaHumanCharacterWardrobeEditingTool::Wardrobe:
		{
			UMetaHumanCharacterEditorWardrobeTool* WardrobeTool = NewObject<UMetaHumanCharacterEditorWardrobeTool>(InSceneState.ToolManager);
			WardrobeTool->SetTarget(Target);
			WardrobeTool->SetTargetWorld(InSceneState.World);
			return WardrobeTool;
		}

		default:
			checkNoEntry();
	}

	return nullptr;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorWardrobeToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass()
		}
	);

	return TypeRequirements;
}

void UMetaHumanCharacterEditorWardrobeToolProperties::PrepareAssetsAction()
{
	GetTypedOuter<UMetaHumanCharacterEditorWardrobeTool>()->PrepareAssets();
}

void UMetaHumanCharacterEditorWardrobeToolProperties::UnprepareAssetsAction()
{
	GetTypedOuter<UMetaHumanCharacterEditorWardrobeTool>()->UnprepareAssets();
}

void UMetaHumanCharacterEditorWardrobeTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("WardrobeToolName", "Wardrobe"));

	Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	// Wardrobe selection
	PropertyObject = NewObject<UMetaHumanCharacterEditorWardrobeToolProperties>(this);
	PropertyObject->PreviewPalette = Character->GetMutableInternalPreviewPalette();
	PropertyObject->BuildPalette = Character->GetMutableInternalBuildPalette();
	PropertyObject->Character = Character;
	PropertyObject->Selection = MakeShared<FMetaHumanCharacterEditorAssetsViewSelection>();

	AddToolPropertySource(PropertyObject);

	// Rebuild tool when the character's wardrobe paths change
	WardrobePathChangedCharacter = Character->OnWardrobePathsChanged.AddUObject(
		this,
		&UMetaHumanCharacterEditorWardrobeTool::OnWardrobePathsChanged);

	// Rebuild tool when the user settings' wardrobe paths change
	WardrobePathChangedUserSettings = GetMutableDefault<UMetaHumanCharacterEditorSettings>()->OnWardrobePathsChanged.AddUObject(
		this,
		&UMetaHumanCharacterEditorWardrobeTool::OnWardrobePathsChanged);
}

void UMetaHumanCharacterEditorWardrobeTool::Shutdown(EToolShutdownType InShutdownType)
{
	if (Character)
	{
		Character->OnWardrobePathsChanged.Remove(WardrobePathChangedCharacter);
		WardrobePathChangedCharacter.Reset();
	}

	GetMutableDefault<UMetaHumanCharacterEditorSettings>()->OnWardrobePathsChanged.Remove(WardrobePathChangedUserSettings);
	WardrobePathChangedUserSettings.Reset();
}

void UMetaHumanCharacterEditorWardrobeTool::OnWardrobePathsChanged()
{
	// Reactivate the same tool, the previous one will shut down
	GetToolManager()->ActivateTool(EToolSide::Left);
}

void UMetaHumanCharacterEditorWardrobeTool::PrepareAssets()
{
	// Copy all selected items that exists in the runtime palette to the export palette
	for (const TPair<FName, TArray<FMetaHumanCharacterEditorAssetsViewSelection::FItem>>& It : PropertyObject->Selection->ItemsPerDir)
	{
		for (const FMetaHumanCharacterEditorAssetsViewSelection::FItem& Selected : It.Value)
		{
			// TODO: Add here code for triggering asset preparation pipeline (once it's ready)
			FMetaHumanCharacterPaletteItem Item = UE::MetaHuman::Private::SelectedItemToPaletteItem(Selected);
			(void)PropertyObject->BuildPalette->TryAddItem(Item);

			// Instance need to be updated for the generated BP
			PropertyObject->BuildPalette->GetMutableDefaultInstance()->SlotSelections.Emplace(
				Selected.SlotName,
				Item.GetItemKey());
		}
	}
}

void UMetaHumanCharacterEditorWardrobeTool::UnprepareAssets()
{
	// Remove all selected items from the export palette
	for (const TPair<FName, TArray<FMetaHumanCharacterEditorAssetsViewSelection::FItem>>& It : PropertyObject->Selection->ItemsPerDir)
	{
		for (const FMetaHumanCharacterEditorAssetsViewSelection::FItem& Selected : It.Value)
		{
			// TODO: Add here code for triggering asset unpreparation pipeline (once it's ready)
			FMetaHumanCharacterPaletteItem Item = UE::MetaHuman::Private::SelectedItemToPaletteItem(Selected);
			(void)PropertyObject->BuildPalette->TryRemoveItem(Item.GetItemKey());

			// Instance need to be updated for the generated BP
			PropertyObject->BuildPalette->GetMutableDefaultInstance()->SlotSelections.Remove(
				FMetaHumanPipelineSlotSelection(
					Selected.SlotName,
					Item.GetItemKey()));
		}
	}
}

#undef LOCTEXT_NAMESPACE 
