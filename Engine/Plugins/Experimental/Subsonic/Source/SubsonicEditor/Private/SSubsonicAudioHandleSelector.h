// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Containers/Array.h"
#include "Delegates/Delegate.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Templates/SharedPointer.h"
#include "Types/SlateEnums.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class SComboButton;
class SEditableTextBox;
class SWidget;
class UScriptStruct;
struct FGeometry;
struct FKeyEvent;


namespace UE::Subsonic::Editor
{
	/**
	 * Picks the handle of one object a data store holds, by name (see SubsonicAudioHandleTypes.h): a combo button showing
	 * the selected name, which opens a searchable list of the names the handle type already has and a New entry. The
	 * widget's texts name the handle type, as in "Select Sound..." and "New Sound...". New swaps
	 * the button for a text box seeded with whatever was typed into the search. With nothing typed and no name in the
	 * list, the box holds a default name instead, such as Source_01 (see AudioHandleTypes::MakeDefaultName), selected so that
	 * typing replaces it. Enter, or moving focus away from a text the user changed or from a default name, gives the
	 * name; moving focus away from any other seed untouched gives none. Escape, or blank text, goes back to the button,
	 * while text that cannot be a name stays in the box with its error. The widget stays in the text box while there is
	 * nothing to choose from, emptied when it gives no name.
	 *
	 * Asked for a name (bRequestName), the widget opens as soon as it shows: the list when there are names to choose
	 * from, with the most recent highlighted, else the text box, holding a default name. The request ends when a name is
	 * given, or when the user closes the list or leaves the text box without one, which OnNameRequestDeclined reports.
	 *
	 * While OnNameRenamed is bound, the list also offers to rename the selected name, unless OnCanRenameName refuses it:
	 * the text box comes up holding it and reports a different name through OnNameRenamed. Escape, or the name left as it
	 * was, renames nothing.
	 *
	 * The text box refuses what OnGetNameError faults, such as a name an event or a collection parameter already holds
	 * (see AudioHandleTypes::GetNewNameError and AudioHandleTypes::GetRenameError), and otherwise only what AudioHandleTypes::GetNameError
	 * faults.
	 *
	 * The widget keeps no name of its own. It shows SelectedName, offers what OnGetNames returns -- asked each time the
	 * list opens, with SelectedName added when it is missing -- and reports a chosen or created name through
	 * OnNameCommitted for the owner to store.
	 */
	class SSubsonicAudioHandleSelector : public SCompoundWidget
	{
	public:
		// The names to list, in the order to list them.
		DECLARE_DELEGATE_RetVal(TArray<FName>, FOnGetNames);

		DECLARE_DELEGATE_OneParam(FOnNameCommitted, FName /*Name*/);

		DECLARE_DELEGATE_TwoParams(FOnNameRenamed, FName /*OldName*/, FName /*NewName*/);

		// Whether the list may offer to rename Name, as when the collection declares it rather than inheriting it.
		DECLARE_DELEGATE_RetVal_OneParam(bool, FOnCanRenameName, FName /*Name*/);

		// Why Text cannot be the name given, or empty text. RenamedName is the name a rename replaces, or NAME_None for a
		// new name.
		DECLARE_DELEGATE_RetVal_TwoParams(FText, FOnGetNameError, const FString& /*Text*/, FName /*RenamedName*/);

		// The description of a name (see AudioHandleTypes::GetHandleDescription), or empty text when it has none.
		DECLARE_DELEGATE_RetVal_OneParam(FText, FOnGetHandleDescription, FName /*Name*/);

		SLATE_BEGIN_ARGS(SSubsonicAudioHandleSelector)
			: _bRequestName(false)
		{ }
			// The handle type (see SubsonicDataStoreHandle.h), whose DisplayName words the widget's texts.
			SLATE_ARGUMENT(const UScriptStruct*, HandleType)

			SLATE_ATTRIBUTE(FName, SelectedName)

			SLATE_EVENT(FOnGetNames, OnGetNames)

			SLATE_EVENT(FOnNameCommitted, OnNameCommitted)

			// Whether the widget asks for a name as soon as it shows.
			SLATE_ARGUMENT(bool, bRequestName)

			// Fired when the user leaves a name request without giving a name.
			SLATE_EVENT(FSimpleDelegate, OnNameRequestDeclined)

			// Fired when the user renames the selected name.
			SLATE_EVENT(FOnNameRenamed, OnNameRenamed)

			// Asked when the list opens; while unbound, any selected name can be renamed.
			SLATE_EVENT(FOnCanRenameName, OnCanRenameName)

			SLATE_EVENT(FOnGetNameError, OnGetNameError)

			// What hovering the selected name, or a name in the list, shows; without a description the selector's own
			// tooltip shows.
			SLATE_EVENT(FOnGetHandleDescription, OnGetHandleDescription)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		TSharedRef<SWidget> BuildMenuContent();

		// Swaps the button for the text box, starting it with SeedText, to give a new name.
		void BeginNewName(const FText& SeedText);

		// Swaps the button for the text box, starting it with the selected name, to rename that name.
		void BeginRename();

		// Swaps the button for the text box, starting it with SeedText, which is a default name when bIsDefaultName.
		void BeginTextEntry(const FText& SeedText, bool bIsDefaultName);

		// Whether the list has a name to offer: one OnGetNames returns, or the selected name.
		bool HasNamesToList() const;

		// The name the text box suggests for a new name (see AudioHandleTypes::MakeDefaultName), or NAME_None.
		FName MakeDefaultName() const;

		// Whether the text box is up to rename RenamedName rather than to give a new name.
		bool IsRenaming() const;

		// Whether the text box selects its text when it takes focus, so that typing replaces it: the name a rename
		// replaces, or a default name.
		bool ShouldSelectAllText() const;

		// Goes back to the button, or empties the text box when there is nothing to choose from or hold.
		void CancelNewName();

		// Opens the list, or the text box when there is nothing to choose from. Runs once the widget shows, as the
		// list places itself under the button.
		EActiveTimerReturnType HandleOpenNameRequest(double CurrentTime, float DeltaTime);

		void HandleMenuOpenChanged(bool bIsOpen);

		// Declines the request unless the list gave a name or opened the text box, which it reports only after it
		// has closed.
		EActiveTimerReturnType HandleRequestMenuClosed(double CurrentTime, float DeltaTime);

		void DeclineNameRequest();

		void HandleNamePicked(FName Name);
		bool VerifyNewNameText(const FText& Text, FText& OutError) const;
		void HandleNewNameTextCommitted(const FText& Text, ETextCommit::Type CommitType);
		FReply HandleNewNameKeyDown(const FGeometry& MyGeometry, const FKeyEvent& KeyEvent);

		// Gives the text box keyboard focus once the switcher has shown it, which takes a frame or two.
		void FocusNewNameTextBox();
		EActiveTimerReturnType HandleFocusNewNameTextBox(double CurrentTime, float DeltaTime);

		int32 GetActiveModeIndex() const;
		FText GetSelectedNameText() const;
		FSlateColor GetSelectedNameColor() const;
		FText GetNewNameHintText() const;
		FText GetToolTipText() const;

		const UScriptStruct* HandleType = nullptr;
		TAttribute<FName> SelectedName;
		FOnGetNames OnGetNames;
		FOnNameCommitted OnNameCommitted;
		FSimpleDelegate OnNameRequestDeclined;
		FOnNameRenamed OnNameRenamed;
		FOnCanRenameName OnCanRenameName;
		FOnGetNameError OnGetNameError;
		FOnGetHandleDescription OnGetHandleDescription;

		// Whether the text box is up, for a new name or a rename.
		bool bIsEnteringNewName = false;

		// The name the text box renames. NAME_None while it gives a new name.
		FName RenamedName;

		// Whether the widget is waiting for the name it was asked for.
		bool bIsRequestingName = false;

		// What the text box held when it came up. Moving focus away from it unchanged gives no name, unless it is a
		// default name.
		FText NewNameSeed;

		// Whether NewNameSeed is a default name rather than the search text or the name a rename replaces.
		bool bIsSeedDefaultName = false;

		// Frames spent waiting for the text box to take focus.
		int32 NumFocusAttempts = 0;

		TSharedPtr<SComboButton> ComboButton;
		TSharedPtr<SEditableTextBox> NewNameTextBox;
	};
} // namespace UE::Subsonic::Editor
