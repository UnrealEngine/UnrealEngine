// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "SubsonicEventCollectionViews.h"
#include "Types/SlateEnums.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SInlineEditableTextBlock;
class SWidget;
struct FGeometry;
struct FPointerEvent;

namespace UE::Subsonic
{
	class USubsonicEventCollection;
}

namespace UE::Subsonic::Editor
{
	/**
	 * An audio object's row in the Variables tab, under the category of its handle type (see
	 * FCollectionVariablesDetailCustomization): its name with a drop-down menu beside it, whose Rename edits the name in
	 * place, its findings, how many actions use it, and where an inherited one comes from. Hovering the name shows its
	 * description, or how to rename it, then its tags.
	 *
	 * A click selects the row for the Details panel to show. A right-click selects it too, and the Details row's menu, which
	 * also offers Rename, then opens. The row reads the collection but never writes it: a rename is raised for the editor
	 * to apply.
	 */
	class SSubsonicAudioObjectRow : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSubsonicAudioObjectRow) { }
			// Whether the row shows as selected.
			SLATE_ATTRIBUTE(bool, IsSelected)

			// Fired with the audio object's name when the user clicks the row or opens its drop-down, and with its new name
			// when a rename of the selected row takes.
			SLATE_EVENT(FOnSubsonicAudioObjectAction, OnSelect)

			SLATE_EVENT(FOnSubsonicAudioObjectRenamed, OnRename)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const USubsonicEventCollection& InCollection, const FAudioObject& InAudioObject);

		// Starts editing the name, on the next tick, when CanRename.
		void BeginRename();

		// Whether the collection declares the name, as only the collection declaring an audio object renames it.
		bool CanRename() const;

		// The tooltip of a Rename entry: what a rename does, or why CanRename is false.
		FText GetRenameToolTip() const;

		virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

	private:
		TSharedRef<SWidget> BuildMenu();
		void OnMenuOpenChanged(bool bIsOpen);
		void OnNameCommitted(const FText& NewText, ETextCommit::Type CommitType);

		TAttribute<bool> IsSelectedAttribute;
		FOnSubsonicAudioObjectAction OnSelect;
		FOnSubsonicAudioObjectRenamed OnRename;

		TWeakObjectPtr<const USubsonicEventCollection> Collection;
		FAudioObject AudioObject;
		TSharedPtr<SInlineEditableTextBlock> NameText;
	};
} // namespace UE::Subsonic::Editor
