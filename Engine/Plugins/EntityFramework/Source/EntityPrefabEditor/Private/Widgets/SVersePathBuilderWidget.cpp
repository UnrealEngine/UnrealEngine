// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/SVersePathBuilderWidget.h"

#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Internationalization/Text.h"
#include "Styling/AppStyle.h"
#include "TedsVersePathRegistry.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSuggestionTextBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "VersePathBuilderWidget"

void SVersePathBuilderWidget::Construct(const FArguments& InArgs)
{
	using namespace UE::Editor::DataStorage;

	Storage = InArgs._Storage;
	check(Storage != nullptr);
	OnPathChanged = InArgs._OnPathChanged;
	IsRowAcceptable = InArgs._IsRowAcceptable;

	const FString InitialPath = GetVersePathStringForRow(*Storage, InArgs._InitialSelection).GetValueOr(FString());

	ChildSlot
	[
		SNew(SHorizontalBox)

		+ SHorizontalBox::Slot()
		.FillWidth(1.f)
		.VAlign(VAlign_Center)
		[
			SAssignNew(TextBox, SSuggestionTextBox)
				.Text(FText::FromString(InitialPath))
				.HintText(LOCTEXT("VersePathHint", "/Domain/Module"))
				.ForegroundColor(FSlateColor::UseForeground())
				.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
				.OnTextChanged(this, &SVersePathBuilderWidget::OnTextChanged)
				.OnTextCommitted(this, &SVersePathBuilderWidget::OnTextCommitted)
				.OnShowingSuggestions(this, &SVersePathBuilderWidget::OnShowingSuggestions)
		]

		+ SHorizontalBox::Slot()
		.AutoWidth()
		.VAlign(VAlign_Center)
		.Padding(FMargin(4.f, 0.f, 0.f, 0.f))
		[
			SNew(SImage)
			.Image(FAppStyle::Get().GetBrush("Icons.Warning"))
			.Visibility(this, &SVersePathBuilderWidget::GetWarningVisibility)
			.ToolTipText(this, &SVersePathBuilderWidget::GetWarningTooltip)
		]
	];

	// Seed the committed baseline + validation state from the initial selection without firing
	// OnPathChanged (the caller already knows it).
	CurrentLeafRow = InArgs._InitialSelection;
	Validate(InitialPath, /*bFireDelegateOnChange=*/false);
}

void SVersePathBuilderWidget::Validate(const FString& Text, bool bFireDelegateOnChange)
{
	using namespace UE::Editor::DataStorage;

	RowHandle NewRow = InvalidRowHandle;
	EValidationState NewState = EValidationState::Empty;

	if (Text.IsEmpty())
	{
		NewState = EValidationState::Empty;
	}
	else
	{
		const RowHandle Row = ResolveVersePathRow(*Storage, Text).GetValueOr(FTedsRowHandle{});
		const EVersePathKind Kind = GetVersePathKind(*Storage, Row).GetValueOr(EVersePathKind::Undetermined);
		if (Row == InvalidRowHandle)
		{
			NewState = EValidationState::NotFound;
		}
		else if (Kind != EVersePathKind::Module && Kind != EVersePathKind::Domain)
		{
			NewState = EValidationState::NotModuleOrDomain;
		}
		else if (IsRowAcceptable.IsBound() && !IsRowAcceptable.Execute(Row))
		{
			NewState = EValidationState::NotAcceptable;
		}
		else
		{
			NewState = EValidationState::Valid;
			NewRow = Row;
		}
	}

	const bool bRowChanged = (NewRow != CurrentLeafRow);
	ValidationState = NewState;

	// Committing a rejected path keeps the current row, so a typo can't drop it. Only an empty path clears it.
	const bool bCommitsRow = NewState == EValidationState::Valid || NewState == EValidationState::Empty;
	if (bFireDelegateOnChange && bCommitsRow)
	{
		CurrentLeafRow = NewRow;
		if (bRowChanged)
		{
			OnPathChanged.ExecuteIfBound(CurrentLeafRow);
		}
	}
	else if (bFireDelegateOnChange && CurrentLeafRow != InvalidRowHandle)
	{
		// Show the path still in use, not the refused one.
		const FString CurrentPath = GetVersePathStringForRow(*Storage, CurrentLeafRow).GetValueOr(FString());
		TextBox->SetText(FText::FromString(CurrentPath));
		Validate(CurrentPath, /*bFireDelegateOnChange=*/false);
	}
}

void SVersePathBuilderWidget::OnTextChanged(const FText& Text)
{
	// Mid-typing edits validate (so the warning icon and tooltip update live) but do NOT fire
	// OnPathChanged. Firing per-keystroke would open an FScopedTransaction in the caller for
	// every Invalid -> Valid or Valid -> Invalid flip, producing 2+ undo entries per typed
	// path. The change commits to the undo stack only on Enter / focus loss (OnTextCommitted).
	Validate(Text.ToString(), /*bFireDelegateOnChange=*/false);
}

void SVersePathBuilderWidget::OnTextCommitted(const FText& Text, ETextCommit::Type /*CommitType*/)
{
	Validate(Text.ToString(), /*bFireDelegateOnChange=*/true);
}

void SVersePathBuilderWidget::OnShowingSuggestions(const FString& CurrentText, TArray<FString>& OutSuggestions)
{
	using namespace UE::Editor::DataStorage;

	// Split the typed text at the last '/'. Everything to the left (excluding the slash) is the
	// parent path that we resolve to a TEDS row; everything to the right is the partial segment
	// used to filter the children of that parent.
	//
	// Examples:
	//   ""              -> ParentPath="", PartialSeg="" -> show all domain rows
	//   "/"             -> ParentPath="", PartialSeg="" -> show all domain rows
	//   "/Vers"         -> ParentPath="", PartialSeg="Vers" -> domains starting with "Vers"
	//   "/Verse.org/"   -> ParentPath="/Verse.org", PartialSeg="" -> all children of /Verse.org
	//   "/Verse.org/Ra" -> ParentPath="/Verse.org", PartialSeg="Ra" -> children starting with "Ra"
	int32 LastSlash = INDEX_NONE;
	CurrentText.FindLastChar(TEXT('/'), LastSlash);

	// Left(0) returns "" and Left(INDEX_NONE) would be wrong, so guard: treat LastSlash <= 0
	// as root level (no valid parent path to look up).
	const FString ParentPath = (LastSlash > 0) ? CurrentText.Left(LastSlash) : FString();
	const FString PartialSeg = (LastSlash != INDEX_NONE)
		? CurrentText.RightChop(LastSlash + 1)
		: CurrentText;

	if (ParentPath.IsEmpty())
	{
		// Root level: the top-level module and domain rows, which are almost always modules (e.g. "/game").
		const RowHandle RootRow = GetVersePathRootRow(*Storage).GetValueOr(FTedsRowHandle{});
		const TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> TopLevelRows = GetVersePathChildRows(*Storage, RootRow);
		if (TopLevelRows.HasError())
		{
			return;
		}

		for (const RowHandle Row : TopLevelRows.GetValue())
		{
			const EVersePathKind Kind = GetVersePathKind(*Storage, Row).GetValueOr(EVersePathKind::Undetermined);
			if (Kind != EVersePathKind::Module && Kind != EVersePathKind::Domain)
			{
				continue;
			}
			FString Path = GetVersePathStringForRow(*Storage, Row).GetValueOr(FString());
			if (Path.IsEmpty())
			{
				continue;
			}
			// Paths at this level are "/SegmentName". Strip the leading '/' to filter.
			// Use FStringView::StartsWith against PartialSeg's view to avoid a per-candidate
			// FString allocation just for the comparison.
			const FStringView SegName(*Path + 1, Path.Len() - 1);
			if (PartialSeg.IsEmpty()
				|| SegName.StartsWith(FStringView(PartialSeg), ESearchCase::IgnoreCase))
			{
				OutSuggestions.Add(MoveTemp(Path));
			}
		}
	}
	else
	{
		// Non-root: look up the parent row and enumerate its direct children.
		const RowHandle ParentRow = ResolveVersePathRow(*Storage, ParentPath).GetValueOr(FTedsRowHandle{});
		if (ParentRow == InvalidRowHandle)
		{
			return;
		}

		const TValueOrError<TArray<RowHandle>, UE::UnifiedError::FError> ChildRows = GetVersePathChildRows(*Storage, ParentRow);
		if (ChildRows.HasError())
		{
			return;
		}

		for (const RowHandle ChildRow : ChildRows.GetValue())
		{
			// Only what Validate accepts: classes and their members can't be granted access.
			const EVersePathKind ChildKind = GetVersePathKind(*Storage, ChildRow).GetValueOr(EVersePathKind::Undetermined);
			if (ChildKind != EVersePathKind::Module && ChildKind != EVersePathKind::Domain)
			{
				continue;
			}
			const TValueOrError<FName, UE::UnifiedError::FError> ChildName = GetVersePathName(*Storage, ChildRow);
			if (ChildName.HasError())
			{
				continue;
			}
			const FString ChildSeg = ChildName.GetValue().ToString();
			if (PartialSeg.IsEmpty()
				|| ChildSeg.StartsWith(PartialSeg, ESearchCase::IgnoreCase))
			{
				FString ChildPath = GetVersePathStringForRow(*Storage, ChildRow).GetValueOr(FString());
				if (!ChildPath.IsEmpty())
				{
					OutSuggestions.Add(MoveTemp(ChildPath));
				}
			}
		}
	}

	OutSuggestions.Sort();
}

EVisibility SVersePathBuilderWidget::GetWarningVisibility() const
{
	return (ValidationState == EValidationState::NotFound
			|| ValidationState == EValidationState::NotModuleOrDomain
			|| ValidationState == EValidationState::NotAcceptable)
		? EVisibility::Visible
		: EVisibility::Collapsed;
}

FText SVersePathBuilderWidget::GetWarningTooltip() const
{
	switch (ValidationState)
	{
	case EValidationState::NotFound:
		return LOCTEXT("Warning_NotFound",
			"This verse path does not point to a known verse module.");
	case EValidationState::NotModuleOrDomain:
		return LOCTEXT("Warning_NotModuleOrDomain",
			"The verse path must end in a module. Classes, fields, and other kinds are not allowed.");
	case EValidationState::NotAcceptable:
		return LOCTEXT("Warning_NotGrantable",
			"This verse path can't be granted here: another grant uses it, or only Epic-internal definitions can grant this scope.");
	default:
		return FText::GetEmpty();
	}
}

#undef LOCTEXT_NAMESPACE
