// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/Tools/Volume/PCGCreateVolumeTool.h"

#include "InteractiveToolManager.h"
#include "EditorMode/PCGEdModeStyle.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGCreateVolumeTool)

#define LOCTEXT_NAMESPACE "UPCGCreateVolumeTool"

namespace PCGCreateVolumeTool::Constants
{
	const FText ToolDisplayName = LOCTEXT("ToolDisplayName", "Create Volume");
	const FName ToolName = "CreateVolumeTool";
}

FName UPCGInteractiveToolSettings_CreateVolume::GetToolTag() const
{
	return PCGCreateVolumeTool::Constants::ToolName;
}

const UScriptStruct* UPCGInteractiveToolSettings_CreateVolume::GetWorkingDataType() const
{
	// @todo_pcg Add createvolume tool data struct here 
	return nullptr;
}

FSoftObjectPath UPCGInteractiveToolSettings_CreateVolume::GetDefaultGraph() const
{
	return FSoftObjectPath{};
}

bool UPCGInteractiveToolSettings_CreateVolume::ApplyTool(UWorld* World, FText& OutWarning) const
{
	// @todo_pcg: Apply the output of the tool here.
	return false;
}

void UPCGCreateVolumeTool::Setup()
{
	// @todo_pcg: Set up the tool here.
	Super::Setup();
	
	AddToolPropertySource(ToolSettings);
}

void UPCGCreateVolumeTool::Shutdown(EToolShutdownType ShutdownType)
{
	UE::PCG::EditorMode::Tool::Shutdown(this, ShutdownType);

	Super::Shutdown(ShutdownType);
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

	const UPCGInteractiveToolSettings_CreateVolume* Settings = CastChecked<UPCGInteractiveToolSettings_CreateVolume>(ToolSettings);

	/** @todo_pcg: Three click process -
	 *	First click - Point (Location)
	 *	Second click - 2D Plane (X, Y)
	 *	Third click - 3D Box (Z)
	 */
}

FInputRayHit UPCGCreateVolumeTool::IsHitByClick(const FInputDeviceRay& ClickPosition)
{
	using namespace UE::PCG::EditorMode::Scene;
	if (TOptional<FViewHitResult> Result = ViewportRay(ClickPosition, CachedRayParams))
	{
		return Result->ToInputRayHit();
	}

	return {};
}

void UPCGCreateVolumeTool::OnClicked(const FInputDeviceRay& ClickPosition)
{
	UPCGInteractiveToolSettings_CreateVolume* Settings = CastChecked<UPCGInteractiveToolSettings_CreateVolume>(ToolSettings);

	/** @todo_pcg: Three click process -
	 *	First click - Point (Location)
	 *	Second click - 2D Plane (X, Y)
	 *	Third click - 3D Box (Z)
	 */

	// @todo_pcg: Different chords to translate, rotate, scale at any step of the process?
}

void UPCGCreateVolumeTool::ApplyTool() const
{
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
		.ToolDisplayName = PCGCreateVolumeTool::Constants::ToolDisplayName,
		.ToolDisplayMessage = LOCTEXT("CreateVolumeToolDisplayMessage", "Tool not yet implemented."),
		.ToolIcon = FPCGEditorModeStyle::Get().GetBrush("PCGEditorMode.Tools.CreateVolume")
	});
	
	if(UE::PCG::EditorMode::Tool::BuildTool(NewTool) == false)
	{
		return nullptr;
	}	

	return NewTool;
}

#undef LOCTEXT_NAMESPACE
