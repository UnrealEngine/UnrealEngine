// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Select/PCGSelectTool.h"

#include "InteractiveToolManager.h"
#include "PCGComponent.h"
#include "EditorMode/PCGEdModeSettings.h"
#include "EditorMode/PCGEdModeStyle.h"
#include "EditorMode/Tools/Helpers/PCGEdModeSceneVisualizeHelpers.h"
#include "ToolTargetManager.h"
#include "TargetInterfaces/PrimitiveComponentBackedTarget.h"
#include "ToolTargets/PrimitiveComponentToolTarget.h"

#include "BaseBehaviors/SingleClickOrDragBehavior.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "Subsystems/PCGSubsystem.h"
#include "Subsystems/PCGEngineSubsystem.h"
#include "PCGDefaultExecutionSource.h"
#include "PCGParamData.h"
#include "Data/PCGBasePointData.h"
#include "Data/Tool/PCGToolActorsData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGSelectTool)

#define LOCTEXT_NAMESPACE "UPCGSelectTool"

namespace PCGSelectTool
{
namespace Constants
{
	const FText ToolName = LOCTEXT("ToolName", "Select");
	const FText ToolDescription = LOCTEXT("SelectDisplayMessage", "Applies PCG Graph on selected actors.");
	const FName SelectToolTag = "SelectTool";
}
} // namespace PCGSelectTool


FName UPCGInteractiveToolSettings_Select::StaticGetToolTag()
{
	return PCGSelectTool::Constants::SelectToolTag;
}

const UScriptStruct* UPCGInteractiveToolSettings_Select::GetWorkingDataType() const
{
	return FPCGInteractiveToolWorkingData_Actors::StaticStruct();
}

FName UPCGInteractiveToolSettings_Select::GetToolTag() const
{
	return StaticGetToolTag();
}

void UPCGSelectTool::Setup()
{
	AddToolPropertySource(ToolSettings);

	ToolSettings->InitializeWorkingData(PCGSelectTool::Constants::SelectToolTag);

	const FPCGInteractiveToolWorkingData_Actors* WorkingData = ToolSettings->GetTypedWorkingData<FPCGInteractiveToolWorkingData_Actors>(ToolSettings->DataInstance);
	if (WorkingData)
	{
		UPCGParamData* ParamData = WorkingData->GetParamData();
		check(ParamData);
		UPCGMetadata* Metadata = ParamData->MutableMetadata();

		FPCGMetadataAttribute<FSoftObjectPath>* ActorReference = Metadata->FindOrCreateAttribute(PCGPointDataConstants::ActorReferenceAttribute, FSoftObjectPath(), /*bAllowsInterpolation=*/false, /*bOverrideParent=*/false, /*bOverwriteIfTypeMismatch=*/true);
		check(ActorReference);
		for (FSoftObjectPath CurActor : SelectedActors)
		{
			PCGMetadataEntryKey Entry = ParamData->MutableMetadata()->AddEntry();
			ActorReference->SetValue(Entry, CurActor);
		}
	}
}

void UPCGSelectTool::Shutdown(EToolShutdownType ShutdownType)
{
	TWeakObjectPtr<UPCGComponent> Component = ToolSettings->GeneratedResources.GeneratedPCGComponent;
	UE::PCG::EditorMode::Tool::Shutdown(this, ShutdownType);

	Super::Shutdown(ShutdownType);

	if (ShutdownType == EToolShutdownType::Accept)
	{
		// If a PCG component was generated, the default ToolSetting does not delete it at apply.
		// In the case of the Select Tool, we do want to delete it to definitely commit the generated resources.
		DeleteGeneratedPCGComponent(Component);
	}
}

bool UPCGSelectTool::CanAccept() const
{
	return true;
}

void UPCGSelectTool::SetSelectedActors(const TArray<AActor*>& Actors)
{
	SelectedActors.Empty(Actors.Num());
	Algo::Transform(Actors, SelectedActors, [](AActor* Actor) {return FSoftObjectPath{Actor}; });
}

void UPCGSelectTool::DeleteGeneratedPCGComponent(TWeakObjectPtr<UPCGComponent> GeneratedPCGComponent)
{
	if (GeneratedPCGComponent.IsValid())
	{
		GeneratedPCGComponent->GetSubsystem()->ScheduleGeneric(
			[PCGComponent = GeneratedPCGComponent]() -> bool
			{
				if (PCGComponent.IsValid())
				{
					PCGComponent->DestroyComponent();
				}
				return true;
			}, 
			GeneratedPCGComponent.Get(), 
			{ GeneratedPCGComponent->GetGenerationTaskId() });
	}
}

bool UPCGSelectToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return SceneState.TargetManager->CountSelectedAndTargetable(SceneState, FToolTargetTypeRequirements()) > 0;
}

UInteractiveTool* UPCGSelectToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UPCGSelectTool* NewTool = NewObject<UPCGSelectTool>(SceneState.ToolManager);

	NewTool->SetToolInfo(
	{
		.ToolDisplayName = PCGSelectTool::Constants::ToolDescription,
		.ToolDisplayMessage = LOCTEXT("SelectToolDisplayMessage", "Todo_pcg."),
		.ToolIcon = FPCGEditorModeStyle::Get().GetBrush("PCGEditorMode.Tools.Select")
	});

	UToolTarget* const Target = SceneState.TargetManager->BuildFirstSelectedTargetable(SceneState, FToolTargetTypeRequirements());
	NewTool->SetTarget(Target);
	NewTool->SetSelectedActors(SceneState.SelectedActors);

	if (UE::PCG::EditorMode::Tool::BuildTool(NewTool) == false)
	{
		return nullptr;
	}
	return NewTool;
}

#undef LOCTEXT_NAMESPACE
