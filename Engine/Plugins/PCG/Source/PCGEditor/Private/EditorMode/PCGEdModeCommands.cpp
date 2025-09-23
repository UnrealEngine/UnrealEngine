// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorMode/PCGEdModeCommands.h"

#include "PCGEditorModule.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EditorMode/PCGEdModeSettings.h"
#include "EditorMode/PCGEdModeStyle.h"
#include "EditorMode/Tools/Helpers/PCGEdModeEditorUtilities.h"
#include "EditorMode/Tools/Line/PCGDrawSplineTool.h"
#include "EditorMode/Tools/Paint/PCGPaintTool.h"
#include "EditorMode/Tools/Volume/PCGCreateVolumeTool.h"
#include "Logging/StructuredLog.h"
#include "Misc/OutputDeviceNull.h"

#define LOCTEXT_NAMESPACE "PCGEditorMode"

struct FSlateIcon;

FPCGEditorModeCommands::FPCGEditorModeCommands()
	: TCommands(/*InContextName=*/TEXT("PCGEditorModeCommands")
							  , /*InContextDesc=*/LOCTEXT("PCGEditorModeCommands", "PCG Editor Mode")
							  , /*InContextParent=*/NAME_None
							  , /*InStyleSetName=*/FPCGEditorModeStyle::Get().GetStyleSetName()) {}

void FPCGEditorModeCommands::RegisterCommands() {}

FPCGEditorModePaletteCommands::FPCGEditorModePaletteCommands()
	: TCommands(TEXT("PCGEditorModePaletteCommands")
			, LOCTEXT("PCGEditorModePaletteCommands", "PCG Editor Mode - Palette")
			, /*Parent=*/NAME_None
			, /*IconStyleSet=*/FPCGEditorModeStyle::Get().GetStyleSetName()) {}

/**
 * @param CommandInfoSP The shared pointer for the FUICommandInfo
 * @param Name The name of the tool
 * @param IconStyleName The style name for the icon to be used for the button
 */
#define PCG_CONTEXT_COMMAND_INFO(CommandInfoSP, Name, IconStyleName)\
FUICommandInfo::MakeCommandInfo(AsShared()\
	, CommandInfoSP\
	, TEXT("Enter" Name "Context")\
	, LOCTEXT(Name "ContextLabel", Name)\
	, LOCTEXT(Name "ContextToolTip", "Enter '" Name "' context and open corresponding toolkit")\
	, FSlateIcon(FPCGEditorModeStyle::Get().GetStyleSetName(), IconStyleName)\
	, EUserInterfaceActionType::ToggleButton\
	, FInputChord())

void FPCGEditorModePaletteCommands::RegisterCommands()
{
	/*** PCG EDITOR CONTEXTS **/
	PCG_CONTEXT_COMMAND_INFO(LoadLineContextPalette, "Line", "PCGEditorMode.Tools.DrawSpline");
	PCG_CONTEXT_COMMAND_INFO(LoadPaintContextPalette, "Paint", "PCGEditorMode.Context.Paint");
	PCG_CONTEXT_COMMAND_INFO(LoadVolumeContextPalette, "Volume", "PCGEditorMode.Context.Volume");
}

#undef PCG_CONTEXT_COMMAND_INFO

FPCGEditorModeToolCommands::FPCGEditorModeToolCommands()
	: TInteractiveToolCommands(TEXT("PCGEditorModeToolCommands")
						   , LOCTEXT("PCGEditorModeToolCommands", "PCG Editor Mode - Tool Commands")
						   , /*Parent=*/NAME_None
						   , /*IconStyleSet=*/FPCGEditorModeStyle::Get().GetStyleSetName()) {}

/**
  * @param CommandInfoSP The shared pointer for the FUICommandInfo
 * @param Name The name of the tool
 * @param Label The user-forward label for the tool
 * @param ToolTip The tooltip for the tool
 * @param IconStyleName The style name for the icon to be used for the button
 */
#define PCG_TOOL_COMMAND_INFO(CommandInfoSP, Name, Label, ToolTip, IconStyleName)\
FUICommandInfo::MakeCommandInfo(AsShared()\
	, CommandInfoSP\
	, TEXT(Name"Tool")\
	, LOCTEXT(Name"ToolLabel", Label)\
	, LOCTEXT(Name"ToolTip", ToolTip)\
	, FSlateIcon(FPCGEditorModeStyle::Get().GetStyleSetName(), IconStyleName)\
	, EUserInterfaceActionType::ToggleButton\
	, FInputChord())

void FPCGEditorModeToolCommands::RegisterCommands()
{
	TInteractiveToolCommands::RegisterCommands();

	/*** PCG EDITOR MODE TOOLS **/
	PCG_TOOL_COMMAND_INFO(EnableDrawSplineTool, "DrawSpline", "Draw Spline", "Use the 'Draw Spline' tool to build a spline for PCG.", "PCGEditorMode.Tools.DrawSpline");
	PCG_TOOL_COMMAND_INFO(EnableDrawSurfaceTool, "DrawSurface", "Draw Surface", "Use the 'Draw Surface' tool to build a spline for PCG.", "PCGEditorMode.Tools.DrawSurface");
	PCG_TOOL_COMMAND_INFO(EnablePaintTool, "Paint", "Paint", "Use the 'Paint' tool to apply PCG points with a brush.", "PCGEditorMode.Context.Paint");
	PCG_TOOL_COMMAND_INFO(EnableCreateVolumeTool, "CreateVolume", "Create Volume", "Create a PCG volume in the scene.", "PCGEditorMode.Tools.CreateVolume");
}

void FPCGEditorModeToolCommands::RegisterAllToolCommands()
{
	FPCGDrawSplineCommands::Register();
	FPCGPaintCommands::Register();
	FPCGCreateVolumeCommands::Register();
}

void FPCGEditorModeToolCommands::UnregisterAllToolCommands()
{
	FPCGCreateVolumeCommands::Unregister();
	FPCGPaintCommands::Unregister();
	FPCGDrawSplineCommands::Unregister();
}

void FPCGEditorModeToolCommands::GetToolDefaultObjectList(TArray<UInteractiveTool*>& ToolCDOs)
{
	// @todo_pcg: To be populated with tool commands for bindings.
}

TArray<TSharedPtr<FUICommandInfo>> FPCGEditorModeToolCommands::GetLineContextToolCommands()
{
#if USE_PCG_MODE_GRAPHS_AS_BUTTONS
	return PCG::EditorMode::Utility::GetOrCreateUICommandsWithToolTag(AsShared(), "SplineTool");
#else
	return {EnableDrawSplineTool, EnableDrawSurfaceTool};
#endif
}

TArray<TSharedPtr<FUICommandInfo>> FPCGEditorModeToolCommands::GetPaintContextToolCommands()
{
#if USE_PCG_MODE_GRAPHS_AS_BUTTONS
	return PCG::EditorMode::Utility::GetOrCreateUICommandsWithToolTag(AsShared(), "PaintTool");
#else
	return {EnablePaintTool};
#endif
}

TArray<TSharedPtr<FUICommandInfo>> FPCGEditorModeToolCommands::GetVolumeContextToolCommands()
{
#if USE_PCG_MODE_GRAPHS_AS_BUTTONS
	return PCG::EditorMode::Utility::GetOrCreateUICommandsWithToolTag(AsShared(), "VolumeTool");
#else
	return {EnableCreateVolumeTool};
#endif
}

/**
 * Macro for defining a constructor and a helper function to retrieve 
 * @param ToolCommandClassName The tool's class name
 * @param ToolNameLabel A name string for the command context
 * @param ToolClassName The class name of the tool
 */
#define PCG_DEFINE_TOOL_COMMANDS(ToolCommandClassName, Label, Name, ToolClassName )\
ToolCommandClassName::ToolCommandClassName()\
	: TInteractiveToolCommands<ToolCommandClassName>(\
		Name,\
		NSLOCTEXT("PCGEditorModeTools", "PCG" Label "ToolCommands", "PCG Editor Tools - '" Name "' Tool"),\
		NAME_None,\
		FPCGEditorModeStyle::Get().GetStyleSetName()) {}\
void ToolCommandClassName::GetToolDefaultObjectList(TArray<UInteractiveTool*>& ToolCDOs)\
{\
ToolCDOs.Add(GetMutableDefault<ToolClassName>());\
}
PCG_DEFINE_TOOL_COMMANDS(FPCGDrawSplineCommands, "DrawSpline", "Draw Spline", UPCGDrawSplineToolBase);
PCG_DEFINE_TOOL_COMMANDS(FPCGDrawSurfaceCommands, "DrawSurface", "Draw Surface", UPCGDrawSplineToolBase);
PCG_DEFINE_TOOL_COMMANDS(FPCGPaintCommands, "Paint", "Paint", UPCGPaintTool);
PCG_DEFINE_TOOL_COMMANDS(FPCGCreateVolumeCommands, "CreateVolume", "Create Volume", UPCGCreateVolumeTool);

#undef PCG_DEFINE_TOOL_COMMANDS

#undef PCG_TOOL_COMMAND_INFO

#undef LOCTEXT_NAMESPACE
