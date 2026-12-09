// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AccessSpecifier/FieldAccessUtil.h"
#include "Containers/Array.h"
#include "EditorUndoClient.h"
#include "Templates/SharedPointer.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

template <typename OptionType>
class SComboBox;

namespace UE::EntityEditor::AccessSpecifier
{
	/**
	 * Combo box editing one access-specifier axis (ie. Read or Construct) of a set of Field rows
	 */
	class SVerseFieldAccessCombo
		: public SCompoundWidget
		, public FSelfRegisteringEditorUndoClient
	{
	public:
		SLATE_BEGIN_ARGS(SVerseFieldAccessCombo)
				: _Storage(nullptr)
				, _Verb(EFieldAccessVerb::Read)
			{
			}

			SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, Storage)
			SLATE_ARGUMENT(TArray<FFieldAccessTarget>, Targets)
			SLATE_ARGUMENT(EFieldAccessVerb, Verb)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);

		//~ FSelfRegisteringEditorUndoClient
		virtual void PostUndo(bool bSuccess) override;
		virtual void PostRedo(bool bSuccess) override;

	private:
		TOptional<EVerseAccessLevel> GetCommonValue() const;
		/** The Options entry for AccessLevel, or null when AccessLevel is unset or not offered. */
		TSharedPtr<EVerseAccessLevel> FindOptionForAccessLevel(TOptional<EVerseAccessLevel> AccessLevel) const;
		void RefreshFromStorage();

		TSharedRef<SWidget> OnGenerateOptionWidget(TSharedPtr<EVerseAccessLevel> Value) const;
		void OnComboSelectionChanged(TSharedPtr<EVerseAccessLevel> NewSelection, ESelectInfo::Type SelectInfo);
		FText GetSelectionLabel() const;
		EVisibility GetOutOfSetWarningVisibility() const;

		UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;
		TArray<FFieldAccessTarget> Targets;
		EFieldAccessVerb Verb = EFieldAccessVerb::Read;

		TArray<TSharedPtr<EVerseAccessLevel>> Options;
		TSharedPtr<SComboBox<TSharedPtr<EVerseAccessLevel>>> ComboBox;
	};
}
