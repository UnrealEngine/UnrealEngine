// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SVerseAccessSpecifierCombo.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "EntityPrefab.h"
#include "Internationalization/Text.h"
#include "Logging/LogMacros.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "TedsVersePathAccess.h"
#include "UObject/Class.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

DEFINE_LOG_CATEGORY_STATIC(LogVerseAccessSpecifierCombo, Log, All);

#define LOCTEXT_NAMESPACE "VerseAccessSpecifierCombo"

namespace VerseAccessSpecifierComboLocals
{
	FText FormatEnumValue(EVerseAccessLevel Value)
	{
		const UEnum* Enum = StaticEnum<EVerseAccessLevel>();
		return Enum != nullptr
			? Enum->GetDisplayNameTextByValue(static_cast<int64>(Value))
			: FText::AsCultureInvariant(TEXT("(unknown)"));
	}
}

UE::Editor::DataStorage::EVersePathAccessSetting UE::EntityPrefabEditor::ToVersePathAccessSetting(EVerseAccessSpecifierComboVerb Verb)
{
	return Verb == EVerseAccessSpecifierComboVerb::Read
		? UE::Editor::DataStorage::EVersePathAccessSetting::Read
		: UE::Editor::DataStorage::EVersePathAccessSetting::Construct;
}

void SVerseAccessSpecifierCombo::Construct(const FArguments& InArgs)
{
	using namespace UE::Editor::DataStorage;

	Storage = InArgs._Storage;
	VerseRow = InArgs._VerseRow;
	Verb = InArgs._Verb;
	WeakPrefab = InArgs._Prefab;

	// Resolve options once: EpicInternal availability is a property of the row's ancestor
	// chain, which is fixed for the widget's lifetime since VerseRow does not change.
	// Private and Protected are intentionally omitted: Verse only permits them on inner
	// classes or interfaces, and prefab-asset classes are never inner nor interfaces, so
	// offering them would only produce compilation errors when the user picks them.
	Options.Add(MakeShared<EVerseAccessLevel>(EVerseAccessLevel::Public));
	Options.Add(MakeShared<EVerseAccessLevel>(EVerseAccessLevel::Internal));
	Options.Add(MakeShared<EVerseAccessLevel>(EVerseAccessLevel::Scoped));

	if (Storage != nullptr && IsEpicInternalAccessAllowed(*Storage, VerseRow).GetValueOr(false))
	{
		Options.Add(MakeShared<EVerseAccessLevel>(EVerseAccessLevel::EpicInternal));
	}

	// Select the option matching the row's current value so the dropdown highlights it
	// when opened. If no option matches (e.g. Unspecified), leave the selection unset.
	TSharedPtr<EVerseAccessLevel> InitialSelection = FindOptionForCurrentValue();
	LastObservedValue = GetCurrentValue();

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
			.ToolTipText(LOCTEXT("UnspecifiedWarning_Tooltip",
				"Verse access specifier is unset. Pick a value."))
			.Visibility(this, &SVerseAccessSpecifierCombo::GetUnspecifiedWarningVisibility)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		[
			SAssignNew(ComboBox, SComboBox<TSharedPtr<EVerseAccessLevel>>)
			.IsEnabled(this, &SVerseAccessSpecifierCombo::IsEditable)
			.OptionsSource(&Options)
			.InitiallySelectedItem(InitialSelection)
			.ReselectionTriggersOnSelectionChanged(true)
			.OnGenerateWidget(this, &SVerseAccessSpecifierCombo::OnGenerateOptionWidget)
			.OnSelectionChanged(this, &SVerseAccessSpecifierCombo::OnComboSelectionChanged)
			[
				SNew(STextBlock)
				.Text(this, &SVerseAccessSpecifierCombo::GetSelectionLabel)
				.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
			]
		]
	];
}

void SVerseAccessSpecifierCombo::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);

	// Anything could potentially change the access columns and there are no events to indicate they changed, so polling
	// is the only way to notice.
	const TOptional<EVerseAccessLevel> CurrentValue = GetCurrentValue();
	if (CurrentValue == LastObservedValue)
	{
		return;
	}

	// SComboBox::OnSelectionChanged_Internal closes the menu on any non-navigation selection
	// change, so reconciling while the user has it open would slam it shut under them. The next
	// tick after it closes picks the change up.
	if (ComboBox.IsValid() && ComboBox->IsOpen())
	{
		return;
	}

	LastObservedValue = CurrentValue;
	RefreshSelectedItem();
}

void SVerseAccessSpecifierCombo::RefreshSelectedItem()
{
	if (!ComboBox.IsValid())
	{
		return;
	}
	ComboBox->SetSelectedItem(FindOptionForCurrentValue());
}

TSharedPtr<EVerseAccessLevel> SVerseAccessSpecifierCombo::FindOptionForCurrentValue() const
{
	const TOptional<EVerseAccessLevel> CurrentValue = GetCurrentValue();
	if (!CurrentValue.IsSet())
	{
		return TSharedPtr<EVerseAccessLevel>();
	}
	for (const TSharedPtr<EVerseAccessLevel>& Option : Options)
	{
		if (Option.IsValid() && *Option == CurrentValue.GetValue())
		{
			return Option;
		}
	}
	return TSharedPtr<EVerseAccessLevel>();
}

TOptional<EVerseAccessLevel> SVerseAccessSpecifierCombo::ReadAccessValue(
	UE::Editor::DataStorage::ICoreProvider* InStorage,
	UE::Editor::DataStorage::RowHandle InVerseRow,
	EVerseAccessSpecifierComboVerb InVerb)
{
	using namespace UE::Editor::DataStorage;
	if (InStorage == nullptr)
	{
		return {};
	}
	const EVersePathAccessSetting AccessSetting = UE::EntityPrefabEditor::ToVersePathAccessSetting(InVerb);
	return FindVersePathAccess(*InStorage, InVerseRow, AccessSetting).GetValueOr(TOptional<EVerseAccessLevel>());
}

TOptional<EVerseAccessLevel> SVerseAccessSpecifierCombo::GetCurrentValue() const
{
	return ReadAccessValue(Storage, VerseRow, Verb);
}

void SVerseAccessSpecifierCombo::SetCurrentValue(EVerseAccessLevel NewValue)
{
	using namespace UE::Editor::DataStorage;

	if (!IsEditable())
	{
		return;
	}

	// Checked before Modify() so a refused pick doesn't dirty the package.
	if (NewValue == EVerseAccessLevel::EpicInternal && !IsEpicInternalAccessAllowed(*Storage, VerseRow).GetValueOr(false))
	{
		return;
	}

	// Modify() registers the prefab with the transaction, whose annotation captures the access so undo can restore it.
	FScopedTransaction Transaction(LOCTEXT("EditVerseAccessTx", "Edit Verse Access Specifier"));
	if (UEntityPrefab* Prefab = WeakPrefab.Get())
	{
		Prefab->Modify();
	}

	const TValueOrError<void, UE::UnifiedError::FError> Result =
		SetVersePathAccess(*Storage, VerseRow, UE::EntityPrefabEditor::ToVersePathAccessSetting(Verb), NewValue);
	if (Result.HasError())
	{
		UE_LOGF(LogVerseAccessSpecifierCombo, Warning, "Could not set the access level: %ls", *Result.GetError().CreateErrorMessage().ToString());
		Transaction.Cancel();
	}
}

bool SVerseAccessSpecifierCombo::HasVerseRow() const
{
	return Storage != nullptr && Storage->IsRowAvailable(VerseRow);
}

bool SVerseAccessSpecifierCombo::IsEditable() const
{
	return HasVerseRow() && WeakPrefab.IsValid();
}

TSharedRef<SWidget> SVerseAccessSpecifierCombo::OnGenerateOptionWidget(TSharedPtr<EVerseAccessLevel> Value) const
{
	const EVerseAccessLevel Resolved = Value.IsValid() ? *Value : EVerseAccessLevel::Public;
	return SNew(STextBlock)
		.Text(VerseAccessSpecifierComboLocals::FormatEnumValue(Resolved))
		.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"));
}

void SVerseAccessSpecifierCombo::OnComboSelectionChanged(TSharedPtr<EVerseAccessLevel> NewSelection, ESelectInfo::Type SelectInfo)
{
	if (SelectInfo == ESelectInfo::Direct)
	{
		// Programmatic refresh; don't write.
		return;
	}
	if (!NewSelection.IsValid())
	{
		return;
	}
	SetCurrentValue(*NewSelection);
}

FText SVerseAccessSpecifierCombo::GetSelectionLabel() const
{
	const TOptional<EVerseAccessLevel> Value = GetCurrentValue();
	return Value.IsSet()
		? VerseAccessSpecifierComboLocals::FormatEnumValue(Value.GetValue())
		: LOCTEXT("UnspecifiedLabel", "\u2014");
}

EVisibility SVerseAccessSpecifierCombo::GetUnspecifiedWarningVisibility() const
{
	// The user cannot act on the warning when the combo itself is disabled.
	if (!IsEditable())
	{
		return EVisibility::Collapsed;
	}

	return !GetCurrentValue().IsSet()
		? EVisibility::Visible
		: EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
