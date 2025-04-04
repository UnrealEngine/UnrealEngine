// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorCostumeTools.h"

#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorActorInterface.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCharacterPipelineSpecification.h"
#include "MetaHumanCollection.h"
#include "MetaHumanWardrobeItem.h"

#include "Editor/EditorEngine.h"
#include "InteractiveToolManager.h"
#include "SceneManagement.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "ToolTargetManager.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

extern UNREALED_API UEditorEngine* GEditor;

bool UMetaHumanCharacterEditorCostumeToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorCostumeToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	switch (ToolType)
	{
		case EMetaHumanCharacterCostumeEditingTool::Costume:
		{
			UMetaHumanCharacterEditorCostumeTool* CostumeTool = NewObject<UMetaHumanCharacterEditorCostumeTool>(InSceneState.ToolManager);
			CostumeTool->SetTarget(Target);
			CostumeTool->SetTargetWorld(InSceneState.World);
			return CostumeTool;
		}

		default:
			checkNoEntry();
	}

	return nullptr;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorCostumeToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass()
		}
	);

	return TypeRequirements;
}

void UMetaHumanCharacterEditorCostumeTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("CostumeToolName", "Costume"));

	UMetaHumanCharacter* Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	PropertyObject = NewObject<UMetaHumanCharacterEditorCostumeToolProperties>();
	PropertyObject->Collection = Character->GetMutableInternalCollection();

	AddToolPropertySource(PropertyObject);

	UpdateCostumeItems();
}

void UMetaHumanCharacterEditorCostumeTool::UpdateCostumeItems()
{
	if (!PropertyObject || !PropertyObject->Collection)
	{
		return;
	}

	TArray<FMetaHumanCharacterEditorCostumeItem>& CostumeItems = PropertyObject->CostumeItems;
	CostumeItems.Reset();

	const TArray<FMetaHumanCharacterPaletteItem>& PaletteItems = PropertyObject->Collection->GetItems();
	for (const FMetaHumanCharacterPaletteItem& Item : PaletteItems)
	{
		UMetaHumanWardrobeItem* WardrobeItem = Item.WardrobeItem;
		if (Item.SlotName == UE::MetaHuman::CharacterPipelineSlots::Character || !WardrobeItem)
		{
			continue;
		}

		const int32 ItemIndex = CostumeItems.Add(FMetaHumanCharacterEditorCostumeItem());
		CostumeItems[ItemIndex].SlotName = Item.SlotName;
		CostumeItems[ItemIndex].WardrobeItem = WardrobeItem;
	}
}

#undef LOCTEXT_NAMESPACE 
