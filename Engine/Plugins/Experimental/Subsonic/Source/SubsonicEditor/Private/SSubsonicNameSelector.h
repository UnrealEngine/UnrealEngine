// Copyright Epic Games, Inc. All Rights Reserved.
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
struct FGeometry;
struct FKeyEvent;


namespace UE::Subsonic::Editor
{
	/**
	 * Picks the name of one object a data store holds (see SubsonicNameTypes.h): a combo button showing the selected
	 * name, which opens a searchable list of the names the data type already has and a New Name entry. New Name swaps
	 * the button for a text box seeded with whatever was typed into the search. Enter, or moving focus away from a
	 * text the user changed, gives the name; moving focus away from the seed untouched gives none. Escape, or blank
	 * text, goes back to the button, while text that cannot be a name stays in the box with its error. The widget
	 * stays in the text box while there is nothing to choose from.
	 *
	 * Asked for a name (bRequestName), the widget opens as soon as it shows: the list when there are names to choose
	 * from, with the most recent highlighted, else the text box. The request ends when a name is given, or when the
	 * user closes the list or leaves the text box without one, which OnNameRequestDeclined reports.
	 *
	 * While OnNameRenamed is bound, the list also offers to rename the selected name: the text box comes up holding it,
	 * refuses a name OnGetNames already returns (see NameTypes::GetRenameError), and reports a different name through
	 * OnNameRenamed. Escape, or the name left as it was, renames nothing.
	 *
	 * The widget keeps no name of its own. It shows SelectedName, offers what OnGetNames returns -- asked each time the
	 * list opens, with SelectedName added when it is missing -- and reports a chosen or created name through
	 * OnNameCommitted for the owner to store.
	 */
	class SSubsonicNameSelector : public SCompoundWidget
	{
	public:
		// The names to list, in the order to list them.
		DECLARE_DELEGATE_RetVal(TArray<FName>, FOnGetNames);

		DECLARE_DELEGATE_OneParam(FOnNameCommitted, FName /*Name*/);

		DECLARE_DELEGATE_TwoParams(FOnNameRenamed, FName /*OldName*/, FName /*NewName*/);

		SLATE_BEGIN_ARGS(SSubsonicNameSelector)
			: _bRequestName(false)
		{ }
			// The type of data the name addresses, which words the widget's texts.
			SLATE_ARGUMENT(FName, NameType)

			SLATE_ATTRIBUTE(FName, SelectedName)

			SLATE_EVENT(FOnGetNames, OnGetNames)

			SLATE_EVENT(FOnNameCommitted, OnNameCommitted)

			// Whether the widget asks for a name as soon as it shows.
			SLATE_ARGUMENT(bool, bRequestName)

			// Fired when the user leaves a name request without giving a name.
			SLATE_EVENT(FSimpleDelegate, OnNameRequestDeclined)

			// Fired when the user renames the selected name.
			SLATE_EVENT(FOnNameRenamed, OnNameRenamed)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

	private:
		TSharedRef<SWidget> BuildMenuContent();

		// Swaps the button for the text box, starting it with SeedText, to give a new name.
		void BeginNewName(const FText& SeedText);

		// Swaps the button for the text box, starting it with the selected name, to rename that name.
		void BeginRename();

		// Swaps the button for the text box, starting it with SeedText.
		void BeginTextEntry(const FText& SeedText);

		// Whether the text box is up to rename RenamedName rather than to give a new name.
		bool IsRenaming() const;

		// Goes back to the button, unless there is nothing to choose from or hold.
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

		FName NameType;
		TAttribute<FName> SelectedName;
		FOnGetNames OnGetNames;
		FOnNameCommitted OnNameCommitted;
		FSimpleDelegate OnNameRequestDeclined;
		FOnNameRenamed OnNameRenamed;

		// Whether the text box is up, for a new name or a rename.
		bool bIsEnteringNewName = false;

		// The name the text box renames. NAME_None while it gives a new name.
		FName RenamedName;

		// Whether the widget is waiting for the name it was asked for.
		bool bIsRequestingName = false;

		// What the text box held when it came up. Moving focus away from it unchanged gives no name.
		FText NewNameSeed;

		// Frames spent waiting for the text box to take focus.
		int32 NumFocusAttempts = 0;

		TSharedPtr<SComboButton> ComboButton;
		TSharedPtr<SEditableTextBox> NewNameTextBox;
	};
} // namespace UE::Subsonic::Editor
