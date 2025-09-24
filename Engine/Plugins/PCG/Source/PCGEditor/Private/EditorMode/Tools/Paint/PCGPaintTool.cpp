// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Paint/PCGPaintTool.h"

#include "EditorMode/PCGEdModeStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGPaintTool)

#define LOCTEXT_NAMESPACE "UPCGPaintTool"

namespace PCGPaintTool::Constants
{
	const FText ToolName = LOCTEXT("ToolName", "PaintTool");
	const FText ToolDescription = LOCTEXT("DisplayMessage", "Tool not yet implemented.");
}

UPCGPaintSettings::UPCGPaintSettings(const FObjectInitializer& ObjectInitializer)
	: Brush(Cast<UPCGEdModeBrushBase>(
		ObjectInitializer.CreateEditorOnlyDefaultSubobject(
			this,
			GET_MEMBER_NAME_CHECKED(UPCGPaintSettings, Brush),
			UPCGEdModeBrushBase::StaticClass(),
			/*bIsTransient=*/true)))
{} // @todo_pcg: The brush will inevitably be serialized somewhere as the user modifies it.

FText UPCGPaintSettings::GetToolTag() const
{
	return PCGPaintTool::Constants::ToolName;
}

FSoftObjectPath UPCGPaintSettings::GetDefaultGraph() const
{
	return FSoftObjectPath{};
}

bool UPCGPaintSettings::ApplyTool(UWorld* World, FText& OutWarning) const
{
	// @todo_pcg: Apply the output of the tool here.
	return false;
}

void UPCGPaintTool::Setup()
{
	// @todo_pcg: Set up the tool here.
	Super::Setup();

	UPCGPaintSettings* Settings = CastChecked<UPCGPaintSettings>(ToolSettings);

	NotifyError(LOCTEXT("ToolNotYetImplemented", "The tool is not yet implemented."));
}

TSubclassOf<UPCGInteractiveToolSettings> UPCGPaintTool::GetSettingsClass() const
{
	return UPCGPaintSettings::StaticClass();
}

bool UPCGPaintTool::CanAccept() const
{
	// @todo_pcg: true once implemented
	return false;
}

bool UPCGPaintToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return true;
}

UInteractiveTool* UPCGPaintToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UPCGPaintTool* NewTool = NewObject<UPCGPaintTool>(SceneState.ToolManager);

	NewTool->SetToolInfo(
	{
		.ToolDisplayName = PCGPaintTool::Constants::ToolName,
		.ToolDisplayMessage = PCGPaintTool::Constants::ToolDescription,
		.ToolIcon = FPCGEditorModeStyle::Get().GetBrush("PCGEditorMode.Tools.Paint")
	});

	return NewTool;
}

#undef LOCTEXT_NAMESPACE
