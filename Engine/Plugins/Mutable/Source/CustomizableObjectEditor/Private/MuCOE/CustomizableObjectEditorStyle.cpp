// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MuCOE/CustomizableObjectEditorStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/SlateTypes.h"


TSharedPtr<FSlateStyleSet> FCustomizableObjectEditorStyle::CustomizableObjectEditorStyleInstance;


void FCustomizableObjectEditorStyle::Initialize()
{
	// Only register once
	if (!CustomizableObjectEditorStyleInstance.IsValid())
	{
		CustomizableObjectEditorStyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*CustomizableObjectEditorStyleInstance);
	}
}


void FCustomizableObjectEditorStyle::Shutdown()
{
	if (CustomizableObjectEditorStyleInstance.IsValid())
	{
		FSlateStyleRegistry::UnRegisterSlateStyle(*CustomizableObjectEditorStyleInstance.Get());
		ensure(CustomizableObjectEditorStyleInstance.IsUnique());
		CustomizableObjectEditorStyleInstance.Reset();
	}
}


const ISlateStyle& FCustomizableObjectEditorStyle::Get()
{
	return *CustomizableObjectEditorStyleInstance;
}


FName FCustomizableObjectEditorStyle::GetStyleSetName()
{
	static FName StyleSetName(TEXT("CustomizableObjectEditorStyle"));
	return StyleSetName;
}


FString FCustomizableObjectEditorStyle::RelativePathToPluginPath(const FString& RelativePath, const TCHAR* Extension)
{
	static FString ContentDir = IPluginManager::Get().FindPlugin(TEXT("Mutable"))->GetContentDir();
	return (ContentDir / RelativePath) + Extension;
}


#define RootToCoreContentDir Style->RootToCoreContentDir
#define RootToPluginContentDir FCustomizableObjectEditorStyle::RelativePathToPluginPath


TSharedRef<FSlateStyleSet> FCustomizableObjectEditorStyle::Create()
{
	TSharedRef< FSlateStyleSet > Style = MakeShareable(new FSlateStyleSet("CustomizableObjectEditorStyle"));
	Style->SetCoreContentRoot(FPaths::EngineContentDir());
	Style->SetContentRoot(FPaths::EnginePluginsDir() / TEXT("Mutable/Content"));
	
	Style->Set("CustomizableObjectEditor.Save", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/SaveCurrent", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.Save.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/SaveCurrent", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.Compile", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/compile", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.Compile.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/compile", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.CompileOnlySelected", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/compile", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.CompileOnlySelected.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/compile", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.ResetCompileOptions", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/compile", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.ResetCompileOptions.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/compile", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.GraphViewer", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/BlueprintDebugger", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.GraphViewer.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/BlueprintDebugger", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.CodeViewer", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/Debug", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.CodeViewer.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/Debug", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.TextureAnalyzer", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/IssueTracker", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.TextureAnalyzer.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/IssueTracker", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.PerformanceReport", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/simulate", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.PerformanceReport.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/simulate", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.PerformanceAnalyzer", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/simulate", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.PerformanceAnalyzer.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/simulate", CoreStyleConstants::Icon20x20));

	Style->Set("CustomizableObjectEditor.CompileGatherReferences", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/compile", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.CompileGatherReferences.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/compile", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.ClearGatheredReferences", new CORE_IMAGE_BRUSH_SVG("Slate/Starship/Common/Delete", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditor.ClearGatheredReferences.Small", new CORE_IMAGE_BRUSH_SVG("Slate/Starship/Common/Delete", CoreStyleConstants::Icon20x20));
	
	Style->Set("CustomizableObjectEditor.Tabs.Preview", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Persona/PersonaPreviewAnimation", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.Tabs.PreviewSettings", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/AssetIcons/CameraActor_64", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.Tabs.CustomizableObjectProperties", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Persona/SectionSelection", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.Tabs.CustomizableInstanceProperties", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/Details", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.Tabs.NodeGraph", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/blueprint", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditor.Tabs.NodeProperties", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Blueprints/icon_BlueprintEditor_EventGraph", CoreStyleConstants::Icon20x20));

	Style->Set("CustomizableObjectInstanceEditor.SetShowWireframe", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Wireframe_40x", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectInstanceEditor.SetShowWireframe.Small", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Wireframe_40x", CoreStyleConstants::Icon20x20));

	Style->Set("CustomizableObjectInstanceEditor.Save", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/SaveCurrent", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectInstanceEditor.Save.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/SaveCurrent", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectInstanceEditor.ShowParentCO", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/eject", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectInstanceEditor.ShowParentCO.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/eject", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectInstanceEditor.EditParentCO", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/EditorModes", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectInstanceEditor.EditParentCO.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/EditorModes", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectInstanceEditor.TextureAnalyzer", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/IssueTracker", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectInstanceEditor.TextureAnalyzer.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/IssueTracker", CoreStyleConstants::Icon20x20));

	Style->Set("CustomizableObjectEditorViewport.SetShowWireframe", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Wireframe_40x", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditorViewport.SetShowWireframe.Small", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Wireframe_40x", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.SetRealtimePreview", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_MatEd_Realtime_40x", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditorViewport.SetRealtimePreview.Small", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_MatEd_Realtime_40x", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.SetShowBounds", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Bounds_40x", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditorViewport.SetShowBounds.Small", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Bounds_40x", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.SetShowNormals", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Normals_40x", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditorViewport.SetShowNormals.Small", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Normals_40x", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.SetShowTangents", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Tangents_40x", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditorViewport.SetShowTangents.Small", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Tangents_40x", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.SetShowBinormals", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Binormals_40x", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditorViewport.SetShowBinormals.Small", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_Binormals_40x", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.SaveThumbnail", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_SaveThumbnail_40x", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditorViewport.SaveThumbnail.Small", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_SaveThumbnail_40x", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.SetShowPivot", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_ShowPivot_40x", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectEditorViewport.SetShowPivot.Small", new CORE_IMAGE_BRUSH("Editor/Slate/Icons/icon_StaticMeshEd_ShowPivot_40x", CoreStyleConstants::Icon20x20));

	Style->Set("CustomizableObjectEditorViewport.SetShowGrid", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/Grid", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.SetShowSky", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/Reflections", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.SetDrawUVs", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/SetDrawUVs", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectEditorViewport.BakeInstance", new IMAGE_PLUGIN_BRUSH("Icons/BakerIcon", CoreStyleConstants::Icon40x40));

	Style->Set("COEditorViewportLODCommands.TranslateMode", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/EditorViewport/translate", CoreStyleConstants::Icon20x20));
	Style->Set("COEditorViewportLODCommands.RotateMode", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/EditorViewport/rotate", CoreStyleConstants::Icon20x20));
	Style->Set("COEditorViewportLODCommands.ScaleMode", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/EditorViewport/scale", CoreStyleConstants::Icon20x20));
	Style->Set("COEditorViewportLODCommands.RotationGridSnap", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/EditorViewport/angle", CoreStyleConstants::Icon20x20));

	Style->Set("LayoutEditorCommands.AddBlock", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/Layout", CoreStyleConstants::Icon40x40));
	Style->Set("LayoutEditorCommands.AddBlock.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/Layout", CoreStyleConstants::Icon20x20));
	Style->Set("LayoutEditorCommands.RemoveBlock", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/LayoutRemove", CoreStyleConstants::Icon40x40));
	Style->Set("LayoutEditorCommands.RemoveBlock.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/LayoutRemove", CoreStyleConstants::Icon20x20));
	Style->Set("LayoutEditorCommands.GenerateBlocks", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Persona/AnimationPreviewMesh", CoreStyleConstants::Icon40x40));
	Style->Set("LayoutEditorCommands.GenerateBlocks.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Persona/AnimationPreviewMesh", CoreStyleConstants::Icon20x20));

	Style->Set("LayoutBlockSelector.SelectAll", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/LayoutLoad", CoreStyleConstants::Icon40x40));
	Style->Set("LayoutBlockSelector.SelectAll.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/LayoutLoad", CoreStyleConstants::Icon20x20));
	Style->Set("LayoutBlockSelector.SelectNone", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/LayoutSave", CoreStyleConstants::Icon40x40));
	Style->Set("LayoutBlockSelector.SelectNone.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/LayoutSave", CoreStyleConstants::Icon20x20));

	Style->Set("Nodes.ArrowUp", new CORE_IMAGE_BRUSH("Editor/Slate/Old/ArrowUp", CoreStyleConstants::Icon16x16));
	Style->Set("Nodes.ArrowDown", new CORE_IMAGE_BRUSH("Editor/Slate/Old/ArrowDown", CoreStyleConstants::Icon16x16));

	Style->Set("CustomizableObjectDebugger.GenerateMutableGraph", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/blueprint", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectDebugger.GenerateMutableGraph.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/Common/blueprint", CoreStyleConstants::Icon20x20));
	Style->Set("CustomizableObjectDebugger.CompileMutableCode", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/Compile", CoreStyleConstants::Icon40x40));
	Style->Set("CustomizableObjectDebugger.CompileMutableCode.Small", new CORE_IMAGE_BRUSH_SVG("Editor/Slate/Starship/MainToolbar/Compile", CoreStyleConstants::Icon20x20));
	
	FTableRowStyle PerformanceReportRowStyle = FAppStyle::Get().GetWidgetStyle<FTableRowStyle>("TableView.Row");
	PerformanceReportRowStyle.SetEvenRowBackgroundBrush(*FAppStyle::Get().GetBrush("Brushes.AccentBrown"));
	PerformanceReportRowStyle.SetOddRowBackgroundBrush(*FAppStyle::Get().GetBrush("Brushes.AccentGray"));

	Style->Set("CustomizableObjectPerformanceReport.Row", PerformanceReportRowStyle);

	FTableRowStyle PerformanceReportAllEvenRowStyle = PerformanceReportRowStyle;
	PerformanceReportAllEvenRowStyle.SetOddRowBackgroundBrush(PerformanceReportRowStyle.EvenRowBackgroundBrush);

	Style->Set("CustomizableObjectPerformanceReportAllEven.Row", PerformanceReportAllEvenRowStyle);

	FTableRowStyle PerformanceReportAllOddRowStyle = PerformanceReportRowStyle;
	PerformanceReportAllOddRowStyle.SetEvenRowBackgroundBrush(PerformanceReportRowStyle.OddRowBackgroundBrush);

	Style->Set("CustomizableObjectPerformanceReportAllOdd.Row", PerformanceReportAllOddRowStyle);

	return Style;
}

#undef RootToCoreContentDir
#undef RootToPluginContentDir
