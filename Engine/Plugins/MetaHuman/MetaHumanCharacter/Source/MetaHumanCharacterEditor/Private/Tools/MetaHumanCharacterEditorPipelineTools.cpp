// Copyright Epic Games, Inc. All Rights Reserved.

#include "MetaHumanCharacterEditorPipelineTools.h"
#include "MetaHumanCharacter.h"
#include "MetaHumanCharacterEditorActorInterface.h"
#include "MetaHumanCharacterEditorSubsystem.h"
#include "MetaHumanCollection.h"
#include "MetaHumanCollectionPipeline.h"
#include "InteractiveToolManager.h"
#include "SceneManagement.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "Tools/MetaHumanCharacterEditorToolTargetUtil.h"
#include "ToolTargetManager.h"
#include "Subsystem/MetaHumanCharacterBuild.h"
#include "Misc/PackageName.h"

#define LOCTEXT_NAMESPACE "MetaHumanCharacterEditor"

bool UMetaHumanCharacterEditorPipelineToolBuilder::CanBuildTool(const FToolBuilderState& InSceneState) const
{
	const int32 NumTargets = InSceneState.TargetManager->CountSelectedAndTargetableWithPredicate(InSceneState, GetTargetRequirements(), [](UActorComponent& Component)
	{
		return Component.GetOwner()->Implements<UMetaHumanCharacterEditorActorInterface>();
	});

	// Restrict the tool to a single target
	return NumTargets == 1;
}

UInteractiveTool* UMetaHumanCharacterEditorPipelineToolBuilder::BuildTool(const FToolBuilderState& InSceneState) const
{
	UToolTarget* Target = InSceneState.TargetManager->BuildFirstSelectedTargetable(InSceneState, GetTargetRequirements());
	check(Target);

	switch (ToolType)
	{
		case EMetaHumanCharacterPipelineEditingTool::Pipeline:
		{
			UMetaHumanCharacterEditorPipelineTool* PipelineTool = NewObject<UMetaHumanCharacterEditorPipelineTool>(InSceneState.ToolManager);
			PipelineTool->SetTarget(Target);
			PipelineTool->SetTargetWorld(InSceneState.World);
			return PipelineTool;
		}

		default:
			checkNoEntry();
	}

	return nullptr;
}

const FToolTargetTypeRequirements& UMetaHumanCharacterEditorPipelineToolBuilder::GetTargetRequirements() const
{
	static FToolTargetTypeRequirements TypeRequirements(
		TArray<const UClass*>
		{
			UPrimitiveComponentBackedTarget::StaticClass()
		}
	);

	return TypeRequirements;
}

FMetaHumanCharacterEditorBuildParameters UMetaHumanCharacterEditorPipelineToolProperties::MakeBuildParams()
{
	FMetaHumanCharacterEditorBuildParameters BuildParams;

	if (TOptional<FString> UefnProjectFilePath = GetUEFNProjectFile(); UefnProjectFilePath.IsSet())
	{
		BuildParams.UefnProjectFilePath = *UefnProjectFilePath;
	}

	return BuildParams;
}

TOptional<FString> UMetaHumanCharacterEditorPipelineToolProperties::GetUEFNProjectFile() const
{
	if (const IMetaHumanPipelineUEFNInterface* UEFNPipeline = Cast<IMetaHumanPipelineUEFNInterface>(Collection->GetPipeline()))
	{
		return UEFNPipeline->GetUEFNProjectFile();
	}

	return {};
}

void UMetaHumanCharacterEditorPipelineTool::Setup()
{
	Super::Setup();

	SetToolDisplayName(LOCTEXT("PipelineToolName", "Pipeline"));

	Character = UE::ToolTarget::GetTargetMetaHumanCharacter(Target);
	check(Character);

	PropertyObject = NewObject<UMetaHumanCharacterEditorPipelineToolProperties>(this);
	PropertyObject->Character = Character;
	PropertyObject->Collection = Character->GetMutableInternalCollection();

	AddToolPropertySource(PropertyObject);
}

bool UMetaHumanCharacterEditorPipelineTool::CanBuild(FText& OutErrorMsg) const
{
	if (TOptional<FString> UefnProjectFilePath = PropertyObject->GetUEFNProjectFile(); UefnProjectFilePath.IsSet())
	{
		if (UefnProjectFilePath->IsEmpty() || !FPaths::FileExists(*UefnProjectFilePath))
		{
			OutErrorMsg = LOCTEXT("BuildDisabled_UefnProjectFileMissing",
				"UEFN project is not assigned.\n"
				"Select .uefnproject file via UEFN Project File Path option.");
			return false;
		}
	}

	return UMetaHumanCharacterEditorSubsystem::Get()->CanBuildMetaHuman(PropertyObject->Character, OutErrorMsg);
}

void UMetaHumanCharacterEditorPipelineTool::Build() const
{
	FMetaHumanCharacterEditorBuild::BuildMetaHumanCharacter(
		PropertyObject->Character,
		PropertyObject->MakeBuildParams());
}

#undef LOCTEXT_NAMESPACE 
