// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionEditorUIStyle.h"

#include "Brushes/SlateImageBrush.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/StyleColors.h"
#include "Styling/ToolBarStyle.h"
#include "Trace/Detail/LogScope.inl"
#include "SlateOptMacros.h"

#define RootToPluginContentDir FMegaMeshEditorUIStyle::InContent

// This is to fix the issue that SlateStyleMacros like IMAGE_BRUSH look for RootToContentDir but StyleSet->RootToContentDir is how this style is set up
#define RootToContentDir Style->RootToContentDir

TSharedPtr<FSlateStyleSet> FMegaMeshEditorUIStyle::StyleInstance = nullptr;

FString FMegaMeshEditorUIStyle::InContent(const FString& InRelativePath, const TCHAR* InExtension)
{
	static FString ContentDir = IPluginManager::Get().FindPlugin(TEXT("MeshPartition"))->GetContentDir();
	return (ContentDir / InRelativePath) + InExtension;
}

void FMegaMeshEditorUIStyle::Initialize()
{
	if (!StyleInstance.IsValid())
	{
		StyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle(*StyleInstance);
	}
}

void FMegaMeshEditorUIStyle::Shutdown()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*StyleInstance);
	ensure(StyleInstance.IsUnique());
	StyleInstance.Reset();
}

FName FMegaMeshEditorUIStyle::GetStyleSetName()
{
	static FName StyleSetName(TEXT("MegaMeshEditorUIStyle"));
	return StyleSetName;
}


BEGIN_SLATE_FUNCTION_BUILD_OPTIMIZATION
TSharedRef< FSlateStyleSet > FMegaMeshEditorUIStyle::Create()
{
	TSharedRef<FSlateStyleSet> Style = MakeShareable(new FSlateStyleSet(GetStyleSetName()));
	Style->SetContentRoot(IPluginManager::Get().FindPlugin(TEXT("MeshPartition"))->GetContentDir());
	Style->SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Slate"));

	Style->Set("MeshPartition.ViewportToolBar", new IMAGE_PLUGIN_BRUSH_SVG("Icons/ModelingSphere", CoreStyleConstants::Icon16x16));

	Style->Set("MeshPartitionDefinition", new IMAGE_PLUGIN_BRUSH_SVG("Icons/ModelingSphere", CoreStyleConstants::Icon16x16));

	/* Style for a checkbox to represent visibility in the editor level */
	static const FCheckBoxStyle VisibilityToggleStyle = FCheckBoxStyle()
		.SetCheckBoxType(ESlateCheckBoxType::ToggleButton)
		.SetUncheckedImage(IMAGE_PLUGIN_BRUSH_SVG("Icons/NoVisibility", CoreStyleConstants::Icon20x20))
		.SetUncheckedHoveredImage(IMAGE_PLUGIN_BRUSH_SVG("Icons/NoVisibility", CoreStyleConstants::Icon20x20))
		.SetUncheckedPressedImage(IMAGE_PLUGIN_BRUSH_SVG("Icons/NoVisibility", CoreStyleConstants::Icon20x20))
		.SetCheckedImage(IMAGE_PLUGIN_BRUSH_SVG("Icons/Visibility", CoreStyleConstants::Icon20x20))
		.SetCheckedHoveredImage(IMAGE_PLUGIN_BRUSH_SVG("Icons/Visibility", CoreStyleConstants::Icon20x20))
		.SetCheckedPressedImage(IMAGE_PLUGIN_BRUSH_SVG("Icons/Visibility", CoreStyleConstants::Icon20x20));
	Style->Set("VisibilityToggleStyle", VisibilityToggleStyle);

	FSlateColor SelectorColor = FAppStyle::GetSlateColor("SelectorColor");
	FSlateColor SelectionColor = FAppStyle::GetSlateColor("SelectionColor");
	FSlateColor SelectionColor_Inactive = FAppStyle::GetSlateColor("SelectionColor_Inactive");
	FSlateColor SelectionColor_Pressed = FAppStyle::GetSlateColor("SelectionColor_Pressed");

	Style->Set("AutoVisibleIcon16x", new IMAGE_PLUGIN_BRUSH_SVG("Icons/visible_secondary", CoreStyleConstants::Icon16x16));
	Style->Set("AutoVisibleHighlightIcon16x", new IMAGE_PLUGIN_BRUSH_SVG("Icons/visible_secondary", CoreStyleConstants::Icon16x16));
	Style->Set("VisibleIcon16x", new IMAGE_PLUGIN_BRUSH_SVG("Icons/visible", CoreStyleConstants::Icon16x16));
	Style->Set("VisibleHighlightIcon16x", new IMAGE_PLUGIN_BRUSH_SVG("Icons/visible", CoreStyleConstants::Icon16x16));
	Style->Set("NotVisibleIcon16x", new IMAGE_PLUGIN_BRUSH_SVG("Icons/hidden", CoreStyleConstants::Icon16x16));
	Style->Set("NotVisibleHighlightIcon16x", new IMAGE_PLUGIN_BRUSH_SVG("Icons/hidden", CoreStyleConstants::Icon16x16));

	Style->Set("BuildToHeader", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildToHeader", CoreStyleConstants::Icon16x16));
	Style->Set("BoundingBoxHeader", new IMAGE_PLUGIN_BRUSH_SVG("Icons/ModifierBounds_16", CoreStyleConstants::Icon16x16));

	Style->Set("LayerIcon", new IMAGE_PLUGIN_BRUSH_SVG("Icons/Layer_16", CoreStyleConstants::Icon16x16));

	// Ban circle for fully disabled modifiers; a copy of the editor's Sequencer/Column_Widgets/SequencerMute.svg
	Style->Set("ModifierDisabled", new IMAGE_PLUGIN_BRUSH_SVG("Icons/ModifierDisabled_16", CoreStyleConstants::Icon16x16));

	Style->Set("VisibleAutoColor", FSlateColor(FLinearColor::Yellow));
	Style->Set("VisibleColor", FSlateColor(FLinearColor::Green));
	Style->Set("HiddenColor", FSlateColor(FLinearColor::Red));

	Style->Set("BlackBorderFillBrush", new FSlateColorBrush(FStyleColors::Panel));
	Style->Set("BuildCostToolTipTitle", new FSlateColorBrush(FStyleColors::Header));

	Style->Set("BuildCostLow", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildCostLow", CoreStyleConstants::Icon16x16));
	Style->Set("BuildCostMedium", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildCostMedium", CoreStyleConstants::Icon16x16));
	Style->Set("BuildCostHigh", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildCostHigh", CoreStyleConstants::Icon16x16));
	Style->Set("BuildCostAggregate", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildTo_Circle", CoreStyleConstants::Icon16x16));

	auto SetModifierIcon = [&Style](const FName PropertyName, const FString& RelativePath)
	{
		const FString PropertyNameStr = PropertyName.ToString();
		const FName ClassIconName("ClassIcon." + PropertyNameStr);
		const FName ClassThumbnailName("ClassThumbnail." + PropertyNameStr);
		Style->Set(PropertyName, new IMAGE_PLUGIN_BRUSH_SVG(RelativePath, CoreStyleConstants::Icon16x16));
		Style->Set(ClassIconName, new IMAGE_PLUGIN_BRUSH_SVG(RelativePath, CoreStyleConstants::Icon16x16));
		Style->Set(ClassThumbnailName, new IMAGE_PLUGIN_BRUSH_SVG(RelativePath, CoreStyleConstants::Icon64x64));
	};

	SetModifierIcon("BooleanModifier", "Icons/ModifierBoolean_16");
	SetModifierIcon("NoiseModifier", "Icons/ModifierNoise_16");
	SetModifierIcon("PatchModifier", "Icons/ModifierPatch_16");
	SetModifierIcon("InstancedPatchModifier", "Icons/ModifierPatchInstance_16");
	SetModifierIcon("SplineModifier", "Icons/ModifierPath_16");
	SetModifierIcon("MeshProjectModifier", "Icons/ModifierProjection_16");
	SetModifierIcon("RemeshModifier", "Icons/ModifierRemesh_16");
	SetModifierIcon("ProjectMeshLayersModifier", "Icons/ModifierSculpt_16");
	SetModifierIcon("TexturePatchModifier", "Icons/ModifierTexturePatch_16");
	SetModifierIcon("LatticeModifier", "Icons/ModifierLattice_16");
	// TODO:
	//SetModifierIcon("MegaMeshInstancedProjectionModifier", "Icons/ModifierInstancedProjection_16");
	//SetModifierIcon("MegaMeshSplineRemeshModifier", "Icons/ModifierSplineRemesh_16");

	Style->Set("BuildTo_Disabled", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildTo_CircleHidden", CoreStyleConstants::Icon16x16));
	Style->Set("BuildTo_Target", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildTo_Circle", CoreStyleConstants::Icon16x16));
	Style->Set("BuildTo_Layer_Auto", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildTo_UpDown_Slim", CoreStyleConstants::Icon16x16));
	Style->Set("BuildTo_Layer_Targeted", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildTo_CircleDown", CoreStyleConstants::Icon16x16));
	Style->Set("BuildTo_Modifier_Auto", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildTo_UpDown_Slim", CoreStyleConstants::Icon16x16));
	Style->Set("BuildTo_Modifier_Targeted", new IMAGE_PLUGIN_BRUSH_SVG("Icons/BuildTo_CircleDown_Slim", CoreStyleConstants::Icon16x16));





	FToolBarStyle FilterToolBar = FToolBarStyle(FAppStyle::GetWidgetStyle<FToolBarStyle>("SlimToolBar"))
		.SetBackground(FSlateNoResource())
		.SetLabelPadding(FMargin(0))
		.SetComboButtonPadding(FMargin(0))
		.SetBlockPadding(FMargin(3, 0))
		.SetIndentedBlockPadding(FMargin(0))
		.SetBackgroundPadding(FMargin(0))
		.SetButtonPadding(FMargin(0))
		.SetCheckBoxPadding(FMargin(0))
		.SetSeparatorBrush(FSlateNoResource())
		.SetSeparatorPadding(FMargin(0));

	Style->Set("OutlinerToolbar", FilterToolBar);

	Style->Set("OutlinerButton", FButtonStyle(FAppStyle::GetWidgetStyle<FButtonStyle>("Button"))
		.SetNormal(FSlateNoResource())
		.SetHovered(BOX_BRUSH("Common/FlatButton", 2.0f / 8.0f, SelectionColor))
		.SetPressed(BOX_BRUSH("Common/FlatButton", 2.0f / 8.0f, SelectionColor_Pressed))
		.SetDisabled(FSlateNoResource())
		.SetNormalPadding(FMargin(0, 0))
		.SetPressedPadding(FMargin(0, 0))
	);

	return Style;
}
END_SLATE_FUNCTION_BUILD_OPTIMIZATION

void FMegaMeshEditorUIStyle::ReloadTextures()
{
	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().GetRenderer()->ReloadTextureResources();
	}
}

TSharedRef<ISlateStyle> FMegaMeshEditorUIStyle::Get()
{
	return StyleInstance.ToSharedRef();
}

#undef RootToPluginContentDir
#undef RootToContentDir