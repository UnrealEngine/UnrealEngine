// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Commands/ECACommand.h"

/**
 * Wrap a widget with a container widget (e.g., insert a SizeBox between a widget and its parent).
 * Follows the same algorithm as FWidgetBlueprintEditorUtils::WrapWidgets.
 */
class FECACommand_WrapWidget : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("wrap_widget"); }
	virtual FString GetDescription() const override { return TEXT("Wrap a widget with a container widget (e.g., insert a SizeBox between a widget and its parent)"); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name of the widget to wrap"), true },
			{ TEXT("wrapper_class"), TEXT("string"), TEXT("Class name of the wrapper widget (e.g., SizeBox, Overlay, Border, ScaleBox)"), true },
			{ TEXT("wrapper_name"), TEXT("string"), TEXT("Name for the new wrapper widget (auto-generated if omitted)"), false },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Unwrap a container widget by removing it and promoting its single child to take its place.
 * Follows the same algorithm as FWidgetBlueprintEditorUtils::ReplaceWidgetWithChildren.
 */
class FECACommand_UnwrapWidget : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("unwrap_widget"); }
	virtual FString GetDescription() const override { return TEXT("Remove a wrapper widget and promote its single child to take its place in the hierarchy"); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name of the wrapper widget to remove"), true },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Move a widget from its current parent to a different parent widget.
 * Note: Slot properties (padding, alignment, size rule) are lost on reparent since a new slot is created.
 */
class FECACommand_ReparentWidget : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("reparent_widget"); }
	virtual FString GetDescription() const override { return TEXT("Move a widget from its current parent to a different parent widget. Slot properties are lost on reparent."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name of the widget to move"), true },
			{ TEXT("new_parent_name"), TEXT("string"), TEXT("Name of the target parent widget"), true },
			{ TEXT("insert_index"), TEXT("number"), TEXT("Position in new parent (-1 or omit to append at end)"), false, TEXT("-1") },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Set layout properties on a widget's slot (padding, alignment, size rule).
 * Slot type is auto-detected and properties are applied accordingly.
 */
class FECACommand_SetSlotProperty : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("set_slot_property"); }
	virtual FString GetDescription() const override { return TEXT("Set layout properties on a widget's slot (padding, alignment, size rule). Slot type is auto-detected."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name of the child widget whose slot to modify"), true },
			{ TEXT("padding"), TEXT("object"), TEXT("Padding as {left, top, right, bottom}"), false },
			{ TEXT("horizontal_alignment"), TEXT("string"), TEXT("Horizontal alignment: Fill, Left, Center, Right"), false },
			{ TEXT("vertical_alignment"), TEXT("string"), TEXT("Vertical alignment: Fill, Top, Center, Bottom"), false },
			{ TEXT("size_rule"), TEXT("string"), TEXT("Size rule: Auto or Fill (only for VerticalBox/HorizontalBox slots)"), false },
			{ TEXT("size_value"), TEXT("number"), TEXT("Fill weight when size_rule is Fill (default 1.0)"), false, TEXT("1.0") },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Set properties directly on a widget (not its slot).
 * Supports common widget properties like Visibility, RenderOpacity,
 * and type-specific properties like SizeBox overrides.
 */
class FECACommand_SetWidgetProperty : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("set_widget_property"); }
	virtual FString GetDescription() const override { return TEXT("Set properties on a widget. Supports common properties (Visibility, RenderOpacity, IsEnabled, ToolTipText) and type-specific properties (SizeBox overrides, TextBlock Text, Spacer Size, Image Opacity). For any other UPROPERTY, uses UE reflection as fallback — works with bool, int, float, string, FName, FText, enums (by name), FVector2D, FLinearColor, FVector, and complex structs via JSON. Use set_slot_property for layout/padding."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name of the widget to modify"), true },
			{ TEXT("properties"), TEXT("object"), TEXT("Key-value pairs of properties to set (e.g., {\"WidthOverride\": 400, \"Visibility\": \"Collapsed\"}). For USpacer Size: use {\"X\":w,\"Y\":h} for both axes, or a single number to set only the height (Y) while preserving the current width."), true },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Add a child widget of any class to a parent widget in a Widget Blueprint.
 * Works with any UWidget subclass — engine types (TextBlock, Image, SizeBox) and
 * project types (CommonTextBlock, WBP_MyWidget_C, etc.).
 */
class FECACommand_AddChildWidget : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("add_child_widget"); }
	virtual FString GetDescription() const override { return TEXT("Add a child widget of any class to a parent widget. Works with engine and project widget types."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("parent_name"), TEXT("string"), TEXT("Name of the parent widget to add the child to"), true },
			{ TEXT("widget_class"), TEXT("string"), TEXT("Class name of the widget to create (e.g., TextBlock, CommonTextBlock, SizeBox, WBP_MyWidget_C)"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name for the new widget"), true },
			{ TEXT("insert_index"), TEXT("number"), TEXT("Position in parent (-1 or omit to append at end)"), false, TEXT("-1") },
			{ TEXT("skip_compile"), TEXT("boolean"), TEXT("Skip blueprint recompile (batch multiple adds, then call compile_widget_blueprint)"), false },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Compile a Widget Blueprint. Use after batching operations with skip_compile=true.
 */
class FECACommand_CompileWidgetBlueprint : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("compile_widget_blueprint"); }
	virtual FString GetDescription() const override { return TEXT("Compile a Widget Blueprint. Use after batching add_child_widget calls with skip_compile=true."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Remove a widget and all its descendants from a Widget Blueprint.
 * The widget is detached from its parent and fully removed from the WidgetTree.
 */
class FECACommand_RemoveWidget : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("remove_widget"); }
	virtual FString GetDescription() const override { return TEXT("Remove a widget and all its descendants from a Widget Blueprint"); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name of the widget to remove"), true },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Set an Image widget's brush resource and/or brush properties.
 * At least one of asset_path, tint, image_size, draw_as, tiling, mirroring, margin, or outline must be provided.
 */
class FECACommand_SetImageBrush : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("set_image_brush"); }
	virtual FString GetDescription() const override { return TEXT("Set an Image widget's brush resource, tint, size, draw type, tiling, mirroring, margin, and outline. All brush properties are optional."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name of the Image widget"), true },
			{ TEXT("asset_path"), TEXT("string"), TEXT("Content path to material or texture (e.g., /Game/UI/M_MyMaterial)"), false },
			{ TEXT("match_size"), TEXT("boolean"), TEXT("If true and asset_path is a Texture2D, resize brush to texture dimensions"), false },
			{ TEXT("tint"), TEXT("object"), TEXT("Brush tint color as {r, g, b, a} (0-1 floats)"), false },
			{ TEXT("image_size"), TEXT("object"), TEXT("Desired size override as {x, y}"), false },
			{ TEXT("draw_as"), TEXT("string"), TEXT("Draw type: Image, Box, Border, RoundedBox, None"), false },
			{ TEXT("tiling"), TEXT("string"), TEXT("Tile mode: NoTile, Horizontal, Vertical, Both"), false },
			{ TEXT("mirroring"), TEXT("string"), TEXT("Mirror mode: NoMirror, Horizontal, Vertical, Both"), false },
			{ TEXT("margin"), TEXT("object"), TEXT("9-slice margin as {left, top, right, bottom} (0-1 UV space)"), false },
			{ TEXT("outline"), TEXT("object"), TEXT("Outline settings for RoundedBox: {corner_radius, corner_radii:{top_left,top_right,bottom_right,bottom_left}, color:{r,g,b,a}, width, rounding_type}"), false },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Configure a PostBufferUpdate widget's UpdateBufferInfos array.
 * Sets which SlatePost render targets to capture when this widget is drawn.
 */
class FECACommand_SetPostBufferUpdateConfig : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("set_post_buffer_update_config"); }
	virtual FString GetDescription() const override { return TEXT("Configure which SlatePost buffers a PostBufferUpdate widget captures. Set buffer indices (0-4) and optional blur updater strength."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name of the PostBufferUpdate widget"), true },
			{ TEXT("buffers"), TEXT("array"), TEXT("Array of buffer indices to capture (0-4), e.g. [0] for SlatePostRT_0"), true },
			{ TEXT("blur_strength"), TEXT("number"), TEXT("If set, adds a PostBufferBlurUpdater per buffer entry with this gaussian blur strength (must be > 0)"), false },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Rename a widget in a Widget Blueprint and update all variable references.
 */
class FECACommand_RenameWidget : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("rename_widget"); }
	virtual FString GetDescription() const override { return TEXT("Rename a widget in a Widget Blueprint, updating all variable references"); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Current name of the widget to rename"), true },
			{ TEXT("new_name"), TEXT("string"), TEXT("New name for the widget"), true },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Read slot layout properties for a widget (padding, alignment, size rule).
 */
class FECACommand_GetSlotProperty : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("get_slot_property"); }
	virtual FString GetDescription() const override { return TEXT("Read layout properties from a widget's slot (padding, alignment, size_rule, size_value). size_value is the fill weight when size_rule is Fill. When size_rule is Auto, size_value reflects the previously configured value and should be ignored."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("widget_name"), TEXT("string"), TEXT("Name of the child widget whose slot to read"), true },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Create a new empty UWidgetAnimation on a Widget Blueprint.
 * The animation appears in the Animations panel and can be referenced in Blueprint graphs.
 */
class FECACommand_CreateWidgetAnimation : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("create_widget_animation"); }
	virtual FString GetDescription() const override { return TEXT("Create a new empty animation on a Widget Blueprint (e.g. Anim_FadeIn). The animation can then be referenced in Blueprint function graphs."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("animation_name"), TEXT("string"), TEXT("Name for the new animation (e.g. Anim_FadeIn)"), true },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Create a complete Widget Blueprint from a JSON spec in a single call.
 * The spec describes the widget hierarchy, slot properties, optional MVVM viewmodels,
 * and bindings. This replaces the N-call pattern (create_umg_widget_blueprint + N×add_child_widget
 * + N×set_slot_property + set_widget_viewmodel + N×add_viewmodel_binding).
 *
 * Spec format:
 *   widget_path     — destination path (e.g. "/Game/UI/WBP_MyWidget")
 *   parent_class    — optional parent class name (default: UserWidget)
 *   widgets         — array of widget descriptors (see below)
 *   viewmodels      — optional array of {name, class} viewmodel contexts
 *   bindings        — optional array of {widget_name, property, vm_name, vm_property}. All bindings use OneWayToDestination mode. Use add_viewmodel_binding for other modes or conversion functions.
 *
 * Widget descriptor fields:
 *   name, class, is_variable, slot (h_align, v_align, padding, size_rule, size_value, anchors, offsets),
 *   brush (asset_path, tint, draw_as), post_buffer (buffers, blur_strength), children[]
 */
class FECACommand_CreateWidgetFromSpec : public IECACommand
{
public:
	virtual FString GetName() const override { return TEXT("create_widget_from_spec"); }
	virtual FString GetDescription() const override { return TEXT("Create a complete Widget Blueprint (hierarchy + slots + MVVM) from a single JSON spec. Replaces the N-call create/add/set pattern with one call. Package/blueprint creation failures are fatal; all other errors (bad widget class, missing parent, etc.) are collected and returned while the blueprint is still saved."); }
	virtual FString GetCategory() const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"),  TEXT("string"), TEXT("Destination asset path (e.g. /Game/UI/WBP_MyWidget)"), true },
			{ TEXT("parent_class"), TEXT("string"), TEXT("Parent class name (default: UserWidget)"), false },
			{ TEXT("widgets"),      TEXT("array"),  TEXT("Widget hierarchy descriptors. Each entry: {name, class, is_variable, slot:{h_align,v_align,padding,size_rule,size_value,anchors,offsets}, children:[...], brush:{asset_path,tint,draw_as}, post_buffer:{buffers,blur_strength}}"), false },
			{ TEXT("viewmodels"),   TEXT("array"),  TEXT("ViewModel contexts: [{class, name(optional)}]. 'name' is informational only \u2014 the context is always registered under the class short name in FN_Main. Bindings must use the class short name in vm_name."), false },
			{ TEXT("bindings"),          TEXT("array"),  TEXT("MVVM bindings: [{widget_name, property, vm_name, vm_property}]. All bindings use OneWayToDestination mode. For other modes or conversion functions, use add_viewmodel_binding after creation."), false },
			{ TEXT("design_size_mode"), TEXT("string"), TEXT("Designer canvas size mode: FillScreen, Custom (UE default if omitted), or Desired"), false },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

/**
 * Set the designer canvas size and mode on a Widget Blueprint.
 * Affects how the widget appears in the WBP designer view.
 */
class FECACommand_SetWidgetDesignSize : public IECACommand
{
public:
	virtual FString GetName()        const override { return TEXT("set_widget_design_size"); }
	virtual FString GetDescription() const override { return TEXT("Set the designer canvas size (DesignTimeSize) and mode on a Widget Blueprint. Use mode='Custom' with size_x/size_y, 'FillScreen', or 'Desired'."); }
	virtual FString GetCategory()    const override { return TEXT("UMG"); }

	virtual TArray<FECACommandParam> GetParameters() const override
	{
		return {
			{ TEXT("widget_path"), TEXT("string"), TEXT("Path to the Widget Blueprint"), true },
			{ TEXT("size_x"),      TEXT("number"), TEXT("Design canvas width in pixels (e.g. 1920)"), false },
			{ TEXT("size_y"),      TEXT("number"), TEXT("Design canvas height in pixels (e.g. 353)"), false },
			{ TEXT("mode"),        TEXT("string"), TEXT("Design size mode: Custom, FillScreen, or Desired"), false },
		};
	}

	virtual FECACommandResult Execute(const TSharedPtr<FJsonObject>& Params) override;
};

