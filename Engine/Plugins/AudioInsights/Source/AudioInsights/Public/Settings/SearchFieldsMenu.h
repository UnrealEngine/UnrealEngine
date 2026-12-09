// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Algo/AllOf.h"
#include "Algo/AnyOf.h"
#include "Delegates/DelegateCombinations.h"
#include "Styling/SlateTypes.h"

class FMenuBuilder;
class SWidget;

namespace UE::Audio::Insights
{
	/** FSearchFieldsMenu
	*
	* Helper class for creating a dropdown menu of checkboxes that select which fields a search box filters against.
	* The field list is supplied explicitly as (display label, pointer-to-member bool) pairs into a settings struct T.
	* The owning view reads T directly in its filter predicate (no reflection), and persists T via the editor settings.
	*/
	template<typename T>
	class FSearchFieldsMenu : public TSharedFromThis<FSearchFieldsMenu<T>>
	{
	public:
		// Each field: display label + pointer-to-member bool in settings struct T
		using FFieldList = TArray<TPair<FText, bool T::*>>;

		/*
		* Constructor
		* @param	InFields	The selectable search fields (display label + pointer-to-member bool in T)
		* @param	InSettings	The initial field-toggle state, typically read from the Editor Preferences
		*/
		FSearchFieldsMenu(FFieldList InFields, const T& InSettings)
			: Fields(MoveTemp(InFields))
			, Settings(InSettings)
		{
		}

		virtual ~FSearchFieldsMenu() = default;

		/* Pass in a FMenuBuilder object to populate a menu with a toggle checkbox per field */
		void BuildMenuContent(FMenuBuilder& OutMenuBuilder);

		/* Build the dropdown combo button that hosts the field-toggle menu */
		TSharedRef<SWidget> MakeComboButton();

		/* The current field-toggle state. The owning view's filter predicate reads this directly. */
		const T& GetSettings() const { return Settings; }

		/* True if at least one field is enabled. Used to disable the search box when nothing is selected. */
		bool AreAnyFieldsEnabled() const
		{
			return Algo::AnyOf(Fields, [this](const TPair<FText, bool T::*>& InField) { return Settings.*(InField.Value); });
		}

		/* True if every field is enabled. Used to disable the reset entry when there is nothing to reset. */
		bool AreAllFieldsEnabled() const
		{
			return Algo::AllOf(Fields, [this](const TPair<FText, bool T::*>& InField) { return Settings.*(InField.Value); });
		}

		/* Cache/write the current field-toggle state from/to editor preferences */
		void ReadFromSettings(const T& InSettings) { Settings = InSettings; }
		void WriteToSettings(T& OutSettings) const { OutSettings = Settings; }

		/* Delegate that notifies when a field toggle has changed */
		FSimpleMulticastDelegate OnSearchFieldsUpdated;

	private:
		void ToggleField(bool T::* InMember)
		{
			Settings.*InMember = !(Settings.*InMember);
			OnSearchFieldsUpdated.Broadcast();
		}

		ECheckBoxState GetFieldCheckState(bool T::* InMember) const
		{
			return Settings.*InMember ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
		}

		void ResetFields()
		{
			for (const auto& [Label, Member] : Fields)
			{
				Settings.*Member = true;
			}

			OnSearchFieldsUpdated.Broadcast();
		}

		bool CanResetFields() const
		{
			return !AreAllFieldsEnabled();
		}

		FFieldList Fields;
		T Settings;
	};
}

#include "Settings/SearchFieldsMenu.inl"
