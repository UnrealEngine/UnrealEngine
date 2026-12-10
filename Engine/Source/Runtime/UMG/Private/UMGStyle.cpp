// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UMGStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyleMacros.h"
#include "Styling/SlateStyleRegistry.h"
#include "Framework/Application/SlateApplication.h"


TSharedPtr< FSlateStyleSet > FUMGStyle::UMGStyleInstance = NULL;

void FUMGStyle::Initialize()
{
	if ( !UMGStyleInstance.IsValid() )
	{
		UMGStyleInstance = Create();
		FSlateStyleRegistry::RegisterSlateStyle( *UMGStyleInstance );
	}
}

void FUMGStyle::Shutdown()
{
	FSlateStyleRegistry::UnRegisterSlateStyle( *UMGStyleInstance );
	ensure( UMGStyleInstance.IsUnique() );
	UMGStyleInstance.Reset();
}

FName FUMGStyle::GetStyleSetName()
{
	static FName StyleSetName("UMGStyle");
	return StyleSetName;
}

#define RootToContentDir Style->RootToContentDir

TSharedRef< FSlateStyleSet > FUMGStyle::Create()
{
	TSharedRef< FSlateStyleSet > Style = MakeShareable(new FSlateStyleSet("UMGStyle"));
	Style->SetContentRoot(FPaths::EngineContentDir() / TEXT("Editor/Slate/UMG"));
	
	Style->Set("MarchingAnts", new BORDER_BRUSH( TEXT("NonMarchingAnts"), FMargin(0.25f), FLinearColor(1,1,1,0.5) ));

	Style->Set("ClassIcon.Widget", new IMAGE_BRUSH(TEXT("Widget"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.CheckBox", new IMAGE_BRUSH_SVG(TEXT("Checkbox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Button", new IMAGE_BRUSH_SVG(TEXT("Button"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.EditableTextBox", new IMAGE_BRUSH_SVG(TEXT("TextBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.EditableText", new IMAGE_BRUSH_SVG(TEXT("EditableTextBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.HorizontalBox", new IMAGE_BRUSH_SVG(TEXT("HorizontalBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.VerticalBox", new IMAGE_BRUSH_SVG(TEXT("VerticalBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Image", new IMAGE_BRUSH_SVG(TEXT("Image"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.CanvasPanel", new IMAGE_BRUSH_SVG(TEXT("CanvasPanel"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.TextBlock", new IMAGE_BRUSH_SVG(TEXT("Text"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Border", new IMAGE_BRUSH_SVG(TEXT("Border"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Slider", new IMAGE_BRUSH_SVG(TEXT("Slider"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Spacer", new IMAGE_BRUSH_SVG(TEXT("Spacer"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.ExpandableArea", new IMAGE_BRUSH_SVG(TEXT("ExpandableArea"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Scrollbox", new IMAGE_BRUSH_SVG(TEXT("Scrollbox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.ProgressBar", new IMAGE_BRUSH_SVG(TEXT("ProgressBar"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.RichTextBlock", new IMAGE_BRUSH_SVG(TEXT("RichText"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.SafeZone", new IMAGE_BRUSH_SVG(TEXT("SafeZone"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.MenuAnchor", new IMAGE_BRUSH_SVG(TEXT("MenuAnchor"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.InvalidationBox", new IMAGE_BRUSH_SVG(TEXT("MenuAnchor"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.RetainerBox", new IMAGE_BRUSH_SVG(TEXT("MenuAnchor"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.ScrollBar", new IMAGE_BRUSH_SVG(TEXT("ScrollBar"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.UniformGridPanel", new IMAGE_BRUSH_SVG(TEXT("UniformGridPanel"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.WidgetSwitcher", new IMAGE_BRUSH_SVG(TEXT("WidgetSwitcher"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.MultiLineEditableText", new IMAGE_BRUSH_SVG(TEXT("EditableTextBoxMultiline"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.MultilineEditableTextBox", new IMAGE_BRUSH_SVG(TEXT("TextBoxMultiline"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Viewport", new IMAGE_BRUSH_SVG(TEXT("Viewport"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.ComboBox", new IMAGE_BRUSH_SVG(TEXT("ComboBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.ComboBoxKey", new IMAGE_BRUSH_SVG(TEXT("ComboBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.ComboBoxString", new IMAGE_BRUSH_SVG(TEXT("ComboBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.ListView", new IMAGE_BRUSH_SVG(TEXT("ListView"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.TileView", new IMAGE_BRUSH_SVG(TEXT("TileView"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.TreeView", new IMAGE_BRUSH_SVG(TEXT("TreeView"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Overlay", new IMAGE_BRUSH_SVG(TEXT("Overlay"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Throbber", new IMAGE_BRUSH_SVG(TEXT("Throbber"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.CircularThrobber", new IMAGE_BRUSH_SVG(TEXT("CircularThrobber"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.NativeWidgetHost", new IMAGE_BRUSH_SVG(TEXT("NativeWidgetHost"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.ScaleBox", new IMAGE_BRUSH_SVG(TEXT("ScaleBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.Sizebox", new IMAGE_BRUSH_SVG(TEXT("Sizebox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.StackBox", new IMAGE_BRUSH_SVG(TEXT("StackBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.SpinBox", new IMAGE_BRUSH_SVG(TEXT("SpinBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.GridPanel", new IMAGE_BRUSH_SVG(TEXT("GridPanel"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.WrapBox", new IMAGE_BRUSH_SVG(TEXT("WrapBox"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.NamedSlot", new IMAGE_BRUSH_SVG(TEXT("NamedSlot"), CoreStyleConstants::Icon16x16));

	Style->Set("ClassIcon.UserWidget", new IMAGE_BRUSH(TEXT("UserWidget"), CoreStyleConstants::Icon16x16));

	Style->Set("ClassIcon.DetailsView", new IMAGE_BRUSH_SVG(TEXT("DetailsView"), CoreStyleConstants::Icon16x16));
	Style->Set("ClassIcon.SinglePropertyView", new IMAGE_BRUSH_SVG(TEXT("SinglePropertyView"), CoreStyleConstants::Icon16x16));

	Style->Set("Animations.TabIcon", new IMAGE_BRUSH(TEXT("Animations_16x"), CoreStyleConstants::Icon16x16));
	Style->Set("Designer.TabIcon", new IMAGE_BRUSH(TEXT("Designer_16x"), CoreStyleConstants::Icon16x16));
	Style->Set("Palette.TabIcon", new IMAGE_BRUSH(TEXT("Palette_16x"), CoreStyleConstants::Icon16x16));
	Style->Set("Sequencer.TabIcon", new IMAGE_BRUSH(TEXT("Timeline_16x"), CoreStyleConstants::Icon16x16));

	Style->Set("Animations.Icon", new IMAGE_BRUSH(TEXT("Animations_40x"), CoreStyleConstants::Icon40x40));
	Style->Set("Animations.Icon.Small", new IMAGE_BRUSH(TEXT("Animations_40x"), CoreStyleConstants::Icon20x20));

	Style->Set("Designer.Icon", new IMAGE_BRUSH(TEXT("Designer_40x"), CoreStyleConstants::Icon40x40));
	Style->Set("Designer.Icon.Small", new IMAGE_BRUSH(TEXT("Designer_40x"), CoreStyleConstants::Icon20x20));

	Style->Set("Palette.Icon", new IMAGE_BRUSH(TEXT("Palette_40x"), CoreStyleConstants::Icon40x40));
	Style->Set("Palette.Icon.Small", new IMAGE_BRUSH(TEXT("Palette_40x"), CoreStyleConstants::Icon20x20));

	Style->Set("Timeline.Icon", new IMAGE_BRUSH(TEXT("Timeline_40x"), CoreStyleConstants::Icon40x40));
	Style->Set("Timeline.Icon.Small", new IMAGE_BRUSH(TEXT("Timeline_40x"), CoreStyleConstants::Icon20x20));

	// Thumbnails
	Style->Set("ClassThumbnail.Border", new IMAGE_BRUSH_SVG(TEXT("Border_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Button", new IMAGE_BRUSH_SVG(TEXT("Button_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.CanvasPanel", new IMAGE_BRUSH_SVG(TEXT("CanvasPanel_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.CheckBox", new IMAGE_BRUSH_SVG(TEXT("Checkmark_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.CircularThrobber", new IMAGE_BRUSH_SVG(TEXT("CircularThrobber_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Viewport", new IMAGE_BRUSH_SVG(TEXT("Viewport_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.ComboBox", new IMAGE_BRUSH_SVG(TEXT("ComboBox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.ComboBoxKey", new IMAGE_BRUSH_SVG(TEXT("ComboBox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.ComboBoxString", new IMAGE_BRUSH_SVG(TEXT("ComboBox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.MultilineEditableText", new IMAGE_BRUSH_SVG(TEXT("EditableTextBoxMultiline_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.EditableText", new IMAGE_BRUSH_SVG(TEXT("EditableTextBox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.ExpandableArea", new IMAGE_BRUSH_SVG(TEXT("ExpandableArea_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Spacer", new IMAGE_BRUSH_SVG(TEXT("Spacer_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.GridPanel", new IMAGE_BRUSH_SVG(TEXT("GridPanel_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.HorizontalBox", new IMAGE_BRUSH_SVG(TEXT("HorizontalBox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Image", new IMAGE_BRUSH_SVG(TEXT("Image_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.List", new IMAGE_BRUSH_SVG(TEXT("List_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.ListView", new IMAGE_BRUSH_SVG(TEXT("List_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.InvalidationBox", new IMAGE_BRUSH_SVG(TEXT("MenuAnchor_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.RetainerBox", new IMAGE_BRUSH_SVG(TEXT("MenuAnchor_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.MenuAnchor", new IMAGE_BRUSH_SVG(TEXT("MenuAnchor_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.NamedSlot", new IMAGE_BRUSH_SVG(TEXT("NamedSlot_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Overlay", new IMAGE_BRUSH_SVG(TEXT("Overlay_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.ProgressBar", new IMAGE_BRUSH_SVG(TEXT("ProgressBar_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.RichTextBlock", new IMAGE_BRUSH_SVG(TEXT("RichText_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.SafeZone", new IMAGE_BRUSH_SVG(TEXT("SafeZone_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.NativeWidgetHost", new IMAGE_BRUSH_SVG(TEXT("NativeHostWidget_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Scalebox", new IMAGE_BRUSH_SVG(TEXT("Scalebox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Scrollbox", new IMAGE_BRUSH_SVG(TEXT("Scrollbox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Sizebox", new IMAGE_BRUSH_SVG(TEXT("Sizebox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Slider", new IMAGE_BRUSH_SVG(TEXT("Slider_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.SpinBox", new IMAGE_BRUSH_SVG(TEXT("SpinBox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.StackBox", new IMAGE_BRUSH_SVG(TEXT("StackBox"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.MultilineEditableTextBox", new IMAGE_BRUSH_SVG(TEXT("TextBoxMultiline_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.EditableTextBox", new IMAGE_BRUSH_SVG(TEXT("TextBox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.TextBlock", new IMAGE_BRUSH_SVG(TEXT("Text_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.Throbber", new IMAGE_BRUSH_SVG(TEXT("Throbber_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.TileView", new IMAGE_BRUSH_SVG(TEXT("TileView_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.TreeView", new IMAGE_BRUSH_SVG(TEXT("TreeView_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.ScrollBar", new IMAGE_BRUSH_SVG(TEXT("ScrollBar_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.UniformGridPanel", new IMAGE_BRUSH_SVG(TEXT("UniformGridPanel_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.VerticalBox", new IMAGE_BRUSH_SVG(TEXT("VerticalBox_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.WidgetSwitcher", new IMAGE_BRUSH_SVG(TEXT("WidgetSwitcher_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.WrapBox", new IMAGE_BRUSH_SVG(TEXT("WrapBox_64"), CoreStyleConstants::Icon64x64));

	Style->Set("ClassThumbnail.DetailsView", new IMAGE_BRUSH_SVG(TEXT("DetailsView_64"), CoreStyleConstants::Icon64x64));
	Style->Set("ClassThumbnail.SinglePropertyView", new IMAGE_BRUSH_SVG(TEXT("SinglePropertyView_64"), CoreStyleConstants::Icon64x64));

	return Style;
}

#undef RootToContentDir

void FUMGStyle::ReloadTextures()
{
	FSlateApplication::Get().GetRenderer()->ReloadTextureResources();
}

const ISlateStyle& FUMGStyle::Get()
{
	return *UMGStyleInstance;
}
