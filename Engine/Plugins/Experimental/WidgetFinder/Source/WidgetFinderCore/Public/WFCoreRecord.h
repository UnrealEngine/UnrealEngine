// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/StringView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/StringBuilder.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "WFCoreTypes.h"

namespace UE::WidgetFinder
{
	/**
	 * Meta vocabulary shared by the two halves of a trait: an extractor writes a key/value pair into a
	 * record's Meta, and a query term of the SAME name reads it back by key. Both sides use these constants
	 * because a spelling mismatch makes the term silently match nothing. FName, the type a term's own name
	 * already has, so the two are comparable directly and case-insensitively.
	 */
	namespace Meta
	{
		inline const FName DisplayText(TEXT("displaytext")); // display text in the view
		inline const FName SourceText(TEXT("sourcetext")); // culture invariant source text
		inline const FName Color(TEXT("color"));
		inline const FName Tint(TEXT("tint"));
		inline const FName BrushName(TEXT("brushname"));
		inline const FName BrushPath(TEXT("brushpath"));
		inline const FName StyleName(TEXT("stylename"));
		inline const FName StyleSetName(TEXT("stylesetname"));
		inline const FName StyleType(TEXT("styletype"));
		inline const FName Tag(TEXT("tag"));
		inline const FName IsA(TEXT("isa"));
		inline const FName TooltipType(TEXT("tooltiptype"));
		inline const FName TooltipText(TEXT("tooltiptext"));
		inline const FName RowCount(TEXT("rowcount"));
		inline const FName LayerNum(TEXT("layernum"));
		inline const FName Pressed(TEXT("pressed"));
		inline const FName Checked(TEXT("checked"));

		/** On a top-level window only. */
		inline const FName WindowActive(TEXT("windowactive")); // true on the regular desktop window the user is working in
		inline const FName WindowRegular(TEXT("windowregular")); // false on a popup window (menu, drop-down), a tooltip or a cursor decorator
		inline const FName WindowType(TEXT("windowtype")); // the kind Slate created it as: Normal, Menu, ToolTip, Notification or CursorDecorator

		/** UMG identity, from the FReflectionMetaData UMG attaches in every build but a Shipping game. */
		inline const FName UMGName(TEXT("umgname")); // widget name in the UMG tree
		inline const FName UMGClassName(TEXT("umgclassname")); // the UWidget's class, eg: Image or W_ItemTag_C
		inline const FName UMGClassPath(TEXT("umgclasspath"));
		inline const FName UMGSrcObjPath(TEXT("umgsrcobjpath")); // the UWidget instance, transient
		inline const FName UMGIsA(TEXT("umgisa")); // the UWidget's class and its parent classes, up to Widget
		inline const FName UMGIsIn(TEXT("umgisin")); // classes of the user widgets owning it, outermost first
		inline const FName UMGAssetName(TEXT("umgassetname")); // the Widget Blueprint declaring the widget
		inline const FName UMGAssetPath(TEXT("umgassetpath"));

		/**
		 * What a material brush draws with, numbered by layer like the brush keys.
		 * The asset is the first one behind a dynamic instance, whose own name says nothing.
		 * The textures are stored as Parameter=Texture elements, since an icon is usually one texture parameter of a shared material.
		 */
		inline const FName BrushMatAssetName(TEXT("brushmatassetname"));
		inline const FName BrushMatAssetPath(TEXT("brushmatassetpath"));
		inline const FName BrushMatTexName(TEXT("brushmattexname"));
		inline const FName BrushMatTexPath(TEXT("brushmattexpath"));

		/** Splits a Parameter=Texture element into its two halves, at the first one that is not escaped. */
		inline constexpr TCHAR KeyValueSeparator = TEXT('=');

		/**
		 * Written before a KeyValueSeparator, a '|' and itself inside either half of a Key=Value element.
		 * A material parameter's name is free text, so without it a name holding one of them would split in the wrong place.
		 */
		inline constexpr TCHAR KeyValueEscape = TEXT('\\');

		/** Does a half of a Key=Value element need this character escaped? '|' is what MultiValueSeparator splits elements at. */
		inline bool IsKeyValueSpecial(TCHAR Char)
		{
			return Char == KeyValueSeparator || Char == KeyValueEscape || Char == TEXT('|');
		}

		/** Appends one half of a Key=Value element, escaped. */
		inline void AppendKeyValueHalf(FStringBuilderBase& Out, FStringView Half)
		{
			for (const TCHAR Char : Half)
			{
				if (IsKeyValueSpecial(Char))
				{
					Out.AppendChar(KeyValueEscape);
				}
				Out.AppendChar(Char);
			}
		}

		/** Appends one half of a Key=Value element as it was before AppendKeyValueHalf escaped it. */
		inline void AppendKeyValueHalfUnescaped(FStringBuilderBase& Out, FStringView Half)
		{
			for (int32 Index = 0; Index < Half.Len(); ++Index)
			{
				if (Half[Index] == KeyValueEscape && Index + 1 < Half.Len())
				{
					++Index;
				}
				Out.AppendChar(Half[Index]);
			}
		}

		/**
		 * Which FName number a brush field's key carries at this layer, so a layered image's overlays reuse the
		 * keys above (brushname, brushname_1, ...). Layer 0 is the widget's own image, so its number is none
		 * rather than zero, and the number is FName's internal form: convert here, or shift every layer.
		 */
		inline int32 LayerKeyNumber(int32 Layer)
		{
			return Layer > 0 ? NAME_EXTERNAL_TO_INTERNAL(Layer) : NAME_NO_NUMBER_INTERNAL;
		}

		/**
		 * A brush field's own key at this layer.
		 * Numbering an interned name costs no lookup, where spelling the layer into the key would intern one per layer per field.
		 */
		inline FName LayerKey(FName Key, int32 Layer)
		{
			return FName(Key, LayerKeyNumber(Layer));
		}

		/**
		 * Joins a list-like meta value's elements (a widget's isa class chain, its tags). Multi-value terms
		 * split on it and match each element, so isa(SImage) needs no glob. Chosen to not occur in Slate type
		 * names or tags.
		 *
		 * Repeating the key instead, which the array below allows, has nowhere to land: a stored row is a key
		 * to value map, TEDS holding each key as one dynamic column. Layer keys number instead (brushname_1),
		 * a layer carrying several fields no separator could express.
		 */
		inline constexpr const TCHAR* MultiValueSeparator = TEXT(" | ");
	}

	/**
	 * Names of FRecord's own members as query fields, shared by the field registry, the value terms reading
	 * the same member, and the default fields a request returns, so none of them can drift apart.
	 * Lazy, so they cost nothing at static initialization. Meta keys are fields too, under their Meta name.
	 */
	namespace Field
	{
		inline const FLazyName Type("type");
		inline const FLazyName Name("name");
		inline const FLazyName Path("path");
		inline const FLazyName WindowTitle("windowtitle");
		inline const FLazyName Src("src");
		inline const FLazyName StableId("stableid");
		inline const FLazyName ParentId("parentid");

		inline const FLazyName Visible("visible");
		inline const FLazyName Enabled("enabled");
		inline const FLazyName Hovered("hovered");
		inline const FLazyName Focused("focused");
		inline const FLazyName Detached("detached");
		inline const FLazyName Focusable("focusable");
		inline const FLazyName Hoverable("hoverable");
		inline const FLazyName CustomNav("customnav");
		inline const FLazyName Navigable("navigable");

		inline const FLazyName Nth("nth");
		inline const FLazyName NthType("nthtype");
		inline const FLazyName Depth("depth");
		inline const FLazyName LastSeenFrame("lastseenframe");

		inline const FLazyName X("x");
		inline const FLazyName Y("y");
		inline const FLazyName AbsWidth("abswidth");
		inline const FLazyName AbsHeight("absheight");
		inline const FLazyName LocalWidth("localwidth");
		inline const FLazyName LocalHeight("localheight");
	}

	/**
	 * One stored row of widget metadata.
	 *
	 * Only scalars copied out of a live SWidget, never a widget pointer, so a record stays valid after its
	 * source widget dies. The cache keeps the weak pointers that resolve a record back to a widget.
	 */
	struct FRecord
	{
		/** Structural, frame-stable identity (see WFIdentity). Primary key in the store. */
		FWidgetId StableId;

		/** StableId of the parent widget, or invalid for a window root. */
		FWidgetId ParentId;

		/** Title of the owning top-level window. */
		FString WindowTitle;

		/** Concrete Slate type from SWidget::GetType (eg: SButton). */
		FString Type;

		/** Friendly name from FReflectionMetaData when present, else the type. */
		FString Name;

		/** Canonical absolute selector path: readable, unique, and a valid query on its own. */
		FString Path;

		/**
		 * State flags (what the widget is right now) and capability flags (what it can be).
		 */
		bool bVisible = false;       // state:      GetVisibility().IsVisible()
		bool bEnabled = false;       // state:      IsEnabled()
		bool bHovered = false;       // state:      IsHovered()
		bool bFocused = false;       // state:      HasAnyUserFocus().IsSet()
		/**
		 * state: not attached to a visible top-level window (an inactive dock tab's content, a dismissed popup).
		 * Stored, not derived like `navigable`, because it comes from tree position, which no other record field carries.
		 */
		bool bDetached = false;
		bool bFocusable = false;     // capability: SupportsKeyboardFocus()
		bool bHoverable = false;     // capability: GetVisibility().IsHitTestVisible()
		bool bHasCustomNav = false;  // capability: FNavigationMetaData present

		/** Navigability test, derived rather than stored so it cannot drift from its inputs. */
		bool IsNavigable() const { return bFocusable && bHoverable && bEnabled; }

		/** Depth from the window root, which is 0. */
		int32 Depth = 0;

		/** Position among the parent's reflector children, and the sibling-order sort key. */
		int32 SiblingIndex = INDEX_NONE;

		/** Position among the parent's children *of the same type*. */
		int32 TypeIndex = INDEX_NONE;

		/**
		 * Geometry from the last paint. Pos is the absolute (DPI-scaled) top-left in desktop space. Size is
		 * the widget's *local* unscaled size, what designers reason about and what `size` matches. AbsSize is
		 * that size scaled into Pos's space, so Pos..Pos+AbsSize is the rect `position` hit-tests.
		 */
		float PosX = 0.0f;
		float PosY = 0.0f;
		float SizeX = 0.0f;
		float SizeY = 0.0f;
		float AbsSizeX = 0.0f;
		float AbsSizeY = 0.0f;

		/**
		 * SNew/SAssignNew call site that created this widget, as "<absolute path>:line": Slate records the
		 * compiler's __FILE__, so the path is the full one, not a leaf filename. Empty in Shipping/Test,
		 * where Slate records no creation location.
		 */
		FString SourceLocation;

		/** Flush frame index this record was last refreshed in, for diagnostics. */
		int64 LastSeenFrame = 0;

		/**
		 * Extensible, type-specific data emitted by traits (eg: text, Save).
		 *
		 * An array, not a map: every backend and the details panel iterate all of it, and the one keyed read
		 * (Matcher::Meta) scans a handful of entries, so a map would only cost more to build and copy on the
		 * records QueryRows materializes in bulk. Keys are unique by convention, a list-like value joining its
		 * elements with MultiValueSeparator rather than repeating a key.
		 */
		TArray<TPair<FName, FString>> Meta;
	};

	using FRecordPtr = TSharedPtr<FRecord>;
}
