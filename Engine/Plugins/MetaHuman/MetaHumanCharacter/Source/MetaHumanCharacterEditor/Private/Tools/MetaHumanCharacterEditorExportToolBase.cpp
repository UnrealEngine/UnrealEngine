// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorExportToolBase.h"

#include "GameFramework/Actor.h"
#include "InteractiveToolManager.h"
#include "MetaHumanCharacterEditorActorInterface.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "ToolTargetManager.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditorExportToolBase"

// Builder

bool UMetaHumanCharacterEditorExportToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorExportToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);
	check(ToolClass);

	UMetaHumanCharacterEditorExportToolBase* NewTool = NewObject<UMetaHumanCharacterEditorExportToolBase>(InSceneState.ToolManager, ToolClass);
	NewTool->SetTarget(Target);
	return NewTool;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorExportToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass()
		}
	);

	return TypeRequirements;
}

// Base Tool

void UMetaHumanCharacterEditorExportToolBase::Setup()
{
	Super::Setup();

	SetToolDisplayName(GetExportToolDisplayName());

	ExportProperties = CreateExportProperties();
	check(ExportProperties);
	ExportProperties->SetFlags(RF_Transactional);
	ExportProperties->RestoreProperties(this);
	AddToolPropertySource(ExportProperties);
}

void UMetaHumanCharacterEditorExportToolBase::Shutdown(EToolShutdownType InShutdownType)
{
	Super::Shutdown(InShutdownType);

	ExportProperties->SaveProperties(this);
}

bool UMetaHumanCharacterEditorExportToolBase::CanExport(FText& OutErrorMsg) const
{
	return true;
}

void UMetaHumanCharacterEditorExportToolBase::Export() const
{
}

FText UMetaHumanCharacterEditorExportToolBase::GetExportButtonText() const
{
	return LOCTEXT("DefaultExportButtonText", "Export");
}

#undef LOCTEXT_NAMESPACE
