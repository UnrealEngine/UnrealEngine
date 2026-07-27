// Copyright Epic Games, Inc. All Rights Reserved.

#include "AccessSpecifier/SVerseFieldAccessCombo.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Internationalization/Text.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "UObject/Class.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "VerseFieldAccessCombo"

namespace UE::EntityEditor::AccessSpecifier
{
	namespace ComboLocals
	{
		FText FormatEnumValue(EVerseAccessLevel Value)
		{
			const UEnum* Enum = StaticEnum<EVerseAccessLevel>();
			return Enum != nullptr
				? Enum->GetDisplayNameTextByValue(static_cast<int64>(Value))
				: FText::AsCultureInvariant(TEXT("(unknown)"));
		}

		// Public and EpicInternal are the only levels this panel can commit to a Field row today.
		// Internal and Scoped appear in the dropdown for discoverability but are greyed out and
		// non-selectable until their Field-row serialization lands.
		bool IsAccessLevelImplemented(EVerseAccessLevel Value)
		{
			return Value == EVerseAccessLevel::Public || Value == EVerseAccessLevel::EpicInternal;
		}
	}

	void SVerseFieldAccessCombo::Construct(const FArguments& InArgs)
	{
		Storage = InArgs._Storage;
		Targets = InArgs._Targets;
		Verb = InArgs._Verb;
		
		Options.Add(MakeShared<EVerseAccessLevel>(EVerseAccessLevel::Public));
		Options.Add(MakeShared<EVerseAccessLevel>(EVerseAccessLevel::Internal));
		Options.Add(MakeShared<EVerseAccessLevel>(EVerseAccessLevel::Scoped));
		if (Storage && AllScopesAllowEpicInternal(*Storage, Targets))
		{
			Options.Add(MakeShared<EVerseAccessLevel>(EVerseAccessLevel::EpicInternal));
		}

		ChildSlot
		[
			SNew(SHorizontalBox)

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(0.f, 0.f, 6.f, 0.f))
			[
				SNew(SImage)
				.Image(FAppStyle::Get().GetBrush("Icons.Warning"))
				.ToolTipText(LOCTEXT("OutOfSetWarning_Tooltip",
					"The current access specifier is not one this panel can set. Picking a value here will overwrite it."))
				.Visibility(this, &SVerseFieldAccessCombo::GetOutOfSetWarningVisibility)
			]

			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SAssignNew(ComboBox, SComboBox<TSharedPtr<EVerseAccessLevel>>)
				.OptionsSource(&Options)
				.InitiallySelectedItem(FindOptionForCurrentValue())
				.OnGenerateWidget(this, &SVerseFieldAccessCombo::OnGenerateOptionWidget)
				.OnSelectionChanged(this, &SVerseFieldAccessCombo::OnComboSelectionChanged)
				[
					SNew(STextBlock)
					.Text(this, &SVerseFieldAccessCombo::GetSelectionLabel)
					.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
				]
			]
		];
	}

	void SVerseFieldAccessCombo::PostUndo(bool bSuccess)
	{
		RefreshFromStorage();
	}

	void SVerseFieldAccessCombo::PostRedo(bool bSuccess)
	{
		RefreshFromStorage();
	}

	void SVerseFieldAccessCombo::RefreshFromStorage()
	{
		// The label re-reads TEDS per frame, only the dropdown's selected-item highlight needs
		// an explicit event after the transaction annotation restores the Field rows.
		if (ComboBox.IsValid())
		{
			ComboBox->SetSelectedItem(FindOptionForCurrentValue());
		}
	}

	TOptional<EVerseAccessLevel> SVerseFieldAccessCombo::GetCommonValue() const
	{
		return Storage
			? ComputeCommonAccess(*Storage, Targets, Verb)
			: TOptional<EVerseAccessLevel>{};
	}

	TSharedPtr<EVerseAccessLevel> SVerseFieldAccessCombo::FindOptionForCurrentValue() const
	{
		const TOptional<EVerseAccessLevel> Current = GetCommonValue();
		if (!Current.IsSet())
		{
			return TSharedPtr<EVerseAccessLevel>();
		}
		for (const TSharedPtr<EVerseAccessLevel>& Option : Options)
		{
			if (Option.IsValid() && *Option == Current.GetValue())
			{
				return Option;
			}
		}
		return TSharedPtr<EVerseAccessLevel>();
	}

	TSharedRef<SWidget> SVerseFieldAccessCombo::OnGenerateOptionWidget(TSharedPtr<EVerseAccessLevel> Value) const
	{
		const EVerseAccessLevel Resolved = Value.IsValid() ? *Value : EVerseAccessLevel::Public;
		const bool bImplemented = ComboLocals::IsAccessLevelImplemented(Resolved);
		// Grey the not-yet-supported levels and explain why on hover
		return SNew(STextBlock)
			.Text(ComboLocals::FormatEnumValue(Resolved))
			.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
			.IsEnabled(bImplemented)
			.ToolTipText(bImplemented
				? FText::GetEmpty()
				: LOCTEXT("AccessLevelComingSoon_Tooltip", "This access level will be available in a future release."));
	}

	void SVerseFieldAccessCombo::OnComboSelectionChanged(TSharedPtr<EVerseAccessLevel> NewSelection, ESelectInfo::Type SelectInfo)
	{
		if (SelectInfo == ESelectInfo::Direct)
		{
			// Programmatic refresh (e.g. PostUndo); don't write.
			return;
		}
		if (!NewSelection.IsValid() || Storage == nullptr)
		{
			return;
		}
		if (!ComboLocals::IsAccessLevelImplemented(*NewSelection))
		{
			// If access level is not yet implemented, gnore the pick and restore
			// the dropdown highlight to the committed value.
			RefreshFromStorage();
			return;
		}
		FScopedTransaction Transaction(LOCTEXT("EditFieldAccessTransaction", "Edit Field Access Specifier"));
		ApplyAccess(*Storage, Targets, Verb, *NewSelection);
	}

	FText SVerseFieldAccessCombo::GetSelectionLabel() const
	{
		const TOptional<EVerseAccessLevel> Value = GetCommonValue();
		if (!Value.IsSet())
		{
			return Targets.Num() > 1
				? LOCTEXT("MultipleValuesLabel", "Multiple Values")
				: LOCTEXT("UnresolvedLabel", "\u2014");
		}
		return ComboLocals::FormatEnumValue(Value.GetValue());
	}

	EVisibility SVerseFieldAccessCombo::GetOutOfSetWarningVisibility() const
	{
		const TOptional<EVerseAccessLevel> Value = GetCommonValue();
		const bool bOutOfSet = Value.IsSet() && !Options.ContainsByPredicate(
			[&Value](const TSharedPtr<EVerseAccessLevel>& Option)
			{
				return Option.IsValid() && *Option == Value.GetValue();
			});
		return bOutOfSet ? EVisibility::Visible : EVisibility::Collapsed;
	}
}

#undef LOCTEXT_NAMESPACE
