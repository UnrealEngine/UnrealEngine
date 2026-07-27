// Copyright Epic Games, Inc. All Rights Reserved.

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
	 * Combo box editing one access-specifier axis (Read or Write) across the Field rows of the
	 * current details panel selection. Offered options are:
	 *  - Public
	 *  - Internal
	 *  - Scoped
	 *  - EpicInternal when every target's verse-path row, or one of its VersePathChildOf
	 *    ancestors, carries FVersePathEpicInternalTag
	 *
	 * TODO: Only Public and EpicInternal are committable
	 * Internal and Scoped are shown greyed with an explanatory tooltip and cannot be selected until their Field-row serialization lands. 
	 * Disagreeing targets display "Multiple Values" a current value outside the offered set displays its name with a
	 * warning icon.
	 *
	 * Writes go through ApplyAccess inside a single FScopedTransaction. Undo/redo restores TEDS
	 * state via each value object's FactoryTransactionAnnotation.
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
		TSharedPtr<EVerseAccessLevel> FindOptionForCurrentValue() const;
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
