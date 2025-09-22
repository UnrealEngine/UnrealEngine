// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Volume/PCGCreateVolumeTool.h"

#include "EditorMode/PCGEdModeStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGCreateVolumeTool)

#define LOCTEXT_NAMESPACE "UPCGCreateVolumeTool"

namespace PCGCreateVolumeTool::Constants
{
	const FText ToolName = LOCTEXT("ToolName", "CreateVolume");
}

FText UPCGCreateVolumeToolSettings::GetToolTag() const
{
	return PCGCreateVolumeTool::Constants::ToolName;
}

FSoftObjectPath UPCGCreateVolumeToolSettings::GetDefaultGraph() const
{
	return FSoftObjectPath{};
}

bool UPCGCreateVolumeToolSettings::ApplyTool(UWorld* World, FText& OutWarning) const
{
	// @todo_pcg: Apply the output of the tool here.
	return false;
}

void UPCGCreateVolumeTool::Setup()
{
	// @todo_pcg: Set up the tool here.
	Super::Setup();

	UPCGCreateVolumeToolSettings* Settings = CastChecked<UPCGCreateVolumeToolSettings>(ToolSettings);

	NotifyError(LOCTEXT("ToolNotYetImplemented", "The tool is not yet implemented."));
}

void UPCGCreateVolumeTool::Shutdown(EToolShutdownType ShutdownType)
{
	// @todo_pcg: Clean up the tool here.
}

void UPCGCreateVolumeTool::OnTick(const float DeltaTime)
{
	Super::OnTick(DeltaTime);
}

bool UPCGCreateVolumeTool::CanAccept() const
{
	// @todo_pcg: true once implemented
	return false;
}

void UPCGCreateVolumeTool::Render(IToolsContextRenderAPI* RenderAPI)
{
	FPrimitiveDrawInterface* PDI = RenderAPI->GetPrimitiveDrawInterface();
	check(PDI);

	const UPCGCreateVolumeToolSettings* Settings = CastChecked<UPCGCreateVolumeToolSettings>(ToolSettings);

	/** @todo_pcg: Three click process -
	 *	First click - Point (Location)
	 *	Second click - 2D Plane (X, Y)
	 *	Third click - 3D Box (Z)
	 */
}

TSubclassOf<UPCGInteractiveToolSettings> UPCGCreateVolumeTool::GetSettingsClass() const
{
	return UPCGCreateVolumeToolSettings::StaticClass();
}

FInputRayHit UPCGCreateVolumeTool::IsHitByClick(const FInputDeviceRay& ClickPosition)
{
	using namespace PCG::EditorMode::Scene;
	if (TOptional<FViewHitResult> Result = ViewportRay(ClickPosition, CachedRayParams))
	{
		return Result->ToInputRayHit();
	}

	return {};
}

void UPCGCreateVolumeTool::OnClicked(const FInputDeviceRay& ClickPosition)
{
	UPCGCreateVolumeToolSettings* Settings = CastChecked<UPCGCreateVolumeToolSettings>(ToolSettings);

	/** @todo_pcg: Three click process -
	 *	First click - Point (Location)
	 *	Second click - 2D Plane (X, Y)
	 *	Third click - 3D Box (Z)
	 */

	// @todo_pcg: Different chords to translate, rotate, scale at any step of the process?
}

bool UPCGCreateVolumeToolBuilder::CanBuildTool(const FToolBuilderState& SceneState) const
{
	return true;
}

UInteractiveTool* UPCGCreateVolumeToolBuilder::BuildTool(const FToolBuilderState& SceneState) const
{
	UPCGCreateVolumeTool* NewTool = NewObject<UPCGCreateVolumeTool>(SceneState.ToolManager);

	NewTool->SetToolInfo(
	{
		.ToolDisplayName = PCGCreateVolumeTool::Constants::ToolName,
		.ToolDisplayMessage = LOCTEXT("CreateVolumeToolDisplayMessage", "Tool not yet implemented."),
		.ToolIcon = FPCGEditorModeStyle::Get().GetBrush("PCGEditorMode.Tools.CreateVolume")
	});

	return NewTool;
}

#undef LOCTEXT_NAMESPACE
