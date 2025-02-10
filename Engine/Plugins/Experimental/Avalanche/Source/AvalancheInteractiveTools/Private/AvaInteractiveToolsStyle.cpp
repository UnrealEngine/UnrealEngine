// Copyright Epic Games, Inc. All Rights Reserved.

#include "AvaInteractiveToolsStyle.h"
#include "Brushes/SlateImageBrush.h"
#include "Containers/StringFwd.h"
#include "Interfaces/IPluginManager.h"
#include "Math/MathFwd.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Styling/ToolBarStyle.h"

FAvaInteractiveToolsStyle::FAvaInteractiveToolsStyle()
	: FSlateStyleSet(TEXT("AvaInteractiveTools"))
{
	const FVector2f Icon16x16(16.0f, 16.0f);

	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(UE_PLUGIN_NAME);
	check(Plugin.IsValid());

	SetContentRoot(Plugin->GetBaseDir() / TEXT("Resources"));
	SetCoreContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate"));

	FToolBarStyle ToolbarStyle = FAppStyle::Get().GetWidgetStyle<FToolBarStyle>("EditorViewportToolBar");
	FTextBlockStyle TextStyle = FAppStyle::Get().GetWidgetStyle<FTextBlockStyle>("SmallText");

	ToolbarStyle
		.SetButtonPadding(FMargin(2.f))
		.SetAllowWrapButton(true)
		.SetIconSize(Icon16x16)
		.SetIconPadding(FMargin(2.f))
		.SetLabelPadding(FMargin(2.f))
		.SetLabelStyle(TextStyle)
		.SetBackground(FSlateColorBrush(FStyleColors::Panel));

	Set("ViewportToolbar", ToolbarStyle);
	Set("AvaInteractiveTools.ToggleViewportToolbar", new IMAGE_BRUSH_SVG("Icons/EditorIcons/visible", Icon16x16));
	Set("AvaInteractiveTools.OpenViewportToolbarSettings", new IMAGE_BRUSH_SVG("Icons/EditorIcons/settings", Icon16x16));

	Set("Icons.Toolbox", new IMAGE_BRUSH(TEXT("Icons/ToolboxIcons/toolbox"), Icon16x16));

	// Categories
	Set("AvaInteractiveTools.Category_2D",       new IMAGE_BRUSH("Icons/ToolboxIcons/rectangle", Icon16x16));
	Set("AvaInteractiveTools.Category_3D",       new IMAGE_BRUSH("Icons/ToolboxIcons/cube", Icon16x16));
	Set("AvaInteractiveTools.Category_Actor",    new CORE_IMAGE_BRUSH(TEXT("Icons/SequencerIcons/icon_Sequencer_Move_24x"), Icon16x16));
	Set("AvaInteractiveTools.Category_Cloner",   new IMAGE_BRUSH_SVG("Icons/ToolboxIcons/cloner", Icon16x16));
	Set("AvaInteractiveTools.Category_Effector", new IMAGE_BRUSH_SVG("Icons/ToolboxIcons/effector", Icon16x16));
	Set("AvaInteractiveTools.Category_Layout",   new IMAGE_BRUSH("Icons/ToolboxIcons/layoutgrid", Icon16x16));

	// Actor Tools
	Set("AvaInteractiveTools.Tool_Actor_Null",   new CORE_IMAGE_BRUSH(TEXT("Icons/SequencerIcons/icon_Sequencer_Move_24x"), Icon16x16));
	Set("AvaInteractiveTools.Tool_Actor_Spline", new IMAGE_BRUSH_SVG("Icons/ToolboxIcons/Toolbar_Spline", Icon16x16));

	FSlateStyleRegistry::RegisterSlateStyle(*this);
}

FAvaInteractiveToolsStyle::~FAvaInteractiveToolsStyle()
{
	FSlateStyleRegistry::UnRegisterSlateStyle(*this);
}
