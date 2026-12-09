// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Framework/SlateDelegates.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/Attribute.h"
#include "Templates/SharedPointer.h"
#include "Widgets/SCompoundWidget.h"

class SWidget;
class UObject;

namespace UE::Workspace
{
	class IWorkspaceEditor;
}

namespace UE::UAF::StateTreeUX
{
	/** Opens a menu at the pointer, the way every picker in the design opens: a context menu, never a dialog. */
	void ShowMenuAtCursor(const TSharedRef<SWidget>& Parent, const TSharedRef<SWidget>& Menu);

	/** A menu opened from a key rather than a click: centred across the parent's window, 140px from its top, as the design does. */
	void ShowMenuForKey(const TSharedRef<SWidget>& Parent, const TSharedRef<SWidget>& Menu);

	/**
	 * Wraps an asset glyph or thumbnail in the design's gestures: a double-click opens its editor (the Blueprint behind a
	 * generated class); a click only runs OnPress, e.g. to select the row's state.
	 */
	TSharedRef<SWidget> MakeAssetGestures(UObject* Asset, const TWeakPtr<UE::Workspace::IWorkspaceEditor>& WorkspaceEditor, const TSharedRef<SWidget>& Content, TFunction<void()> OnPress = nullptr, float HoverRadius = 3.0f);

	/** A short toast, used when an edit is refused so the user hears why. */
	void ShowToast(const FText& Message);

	/** "Not in UAF yet: <Why>", the one wording for every feature the design has and UAF cannot do. */
	FText NotInUAFTip(const FText& Why);

	/** Widget greyed out with the not-in-UAF tooltip: shown for design review, never hidden and never faked. */
	TSharedRef<SWidget> MakeNotInUAF(const TSharedRef<SWidget>& Widget, const FText& Why);

	/**
	 * A dashed outline around its content, as the design draws empty slots and placeholders. Dashes are drawn as
	 * boxes so their length and gap are exact at any size.
	 */
	class SDashedBorder : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SDashedBorder)
			: _Color(FLinearColor(1.0f, 1.0f, 1.0f, 0.3f))
			, _Thickness(1.0f)
			, _Dash(4.0f)
			, _Gap(3.0f)
		{}
			SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_ATTRIBUTE(FSlateColor, Color)
			SLATE_ARGUMENT(float, Thickness)
			SLATE_ARGUMENT(float, Dash)
			SLATE_ARGUMENT(float, Gap)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

	private:
		TAttribute<FSlateColor> Color;
		float Thickness = 1.0f;
		float Dash = 4.0f;
		float Gap = 3.0f;
	};

	/** A design icon at Size, tinted. */
	TSharedRef<SWidget> MakeIcon(FName Name, float Size, const FSlateColor& Tint);

	/** The small circled "+" button on box headers and lanes. */
	TSharedRef<SWidget> MakeAddButton(const FText& ToolTip, FOnClicked OnClicked);

	/** The same 18px icon button with any icon, e.g. the pencil that reassigns an animation. */
	TSharedRef<SWidget> MakeIconButton(FName Tag, FName IconName, const FText& ToolTip, FOnClicked OnClicked);

	/** The small "x" that appears on a hovered row. */
	TSharedRef<SWidget> MakeRemoveButton(const FText& ToolTip, FOnClicked OnClicked, TAttribute<EVisibility> Visibility);

	/** Ordinal, a leading mark, then the text: the row shape shared by conditions, tasks and modifiers. */
	TSharedRef<SWidget> MakeListRow(int32 Ordinal, const TSharedRef<SWidget>& Mark, const FText& Text, const FText& ToolTip = FText(), FOnClicked OnRemove = FOnClicked(), const FText& RemoveToolTip = FText(), const TSharedPtr<SWidget>& ValueEditor = nullptr);

	/** The italic "fx" mark of a function row. */
	TSharedRef<SWidget> MakeFunctionMark();

	/** The orange M before a pose modifier row, in the Modifiers header colour; fx is kept for functions, so the two never read alike. */
	TSharedRef<SWidget> MakeModifierMark();

	/** An italic faint sentence for an empty box, e.g. "Nothing runs on enter." */
	TSharedRef<SWidget> MakeEmptyLine(const FText& Text);

	/** Visible only while Widget is hovered; bind before Widget exists by filling the holder afterwards. */
	TAttribute<EVisibility> MakeVisibleWhileHovered(const TSharedRef<TWeakPtr<SWidget>>& WidgetHolder);
}
