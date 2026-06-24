// Copyright Epic Games, Inc. All Rights Reserved.

#include "Widgets/SVersePathBuilderWidget.h"

#include "DataStorage/Features.h"
#include "Elements/Columns/TedsVersePathRegistryColumns.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementQueryStorageInterfaces.h"
#include "Internationalization/Text.h"
#include "IVerseAccessSpecifierProvider.h"
#include "Containers/PagedArray.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSuggestionTextBox.h"
#include "Widgets/SBoxPanel.h"

#define LOCTEXT_NAMESPACE "VersePathBuilderWidget"

void SVersePathBuilderWidget::Construct(const FArguments& InArgs)
{
	using namespace UE::Editor::DataStorage;
	using namespace UE::Editor::DataStorage::Queries;

	Storage = InArgs._Storage;
	check(Storage != nullptr);
	OnPathChanged = InArgs._OnPathChanged;
	IsRowAcceptable = InArgs._IsRowAcceptable;

	ChildOfHandle = Storage->FindRelationType(VersePathChildOfRelationName);
	TopLevelQueryHandle = Storage->RegisterQuery(
		Select().Where().Any<FVersePathKindModuleTag, FVersePathKindDomainTag>().Compile());

	const FString InitialPath = GetVersePathStringForRow(*Storage, InArgs._InitialSelection);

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

SVersePathBuilderWidget::~SVersePathBuilderWidget()
{
	using namespace UE::Editor::DataStorage;

	// Re-resolve the storage feature here rather than dereferencing the cached `Storage`
	// pointer: at editor shutdown the data-storage feature can be torn down before widget
	// destruction, leaving the cached pointer dangling. If the feature is gone, the engine
	// has already cleaned up our query handle, so skipping the unregister is safe.
	if (TopLevelQueryHandle != InvalidQueryHandle)
	{
		if (ICoreProvider* LiveStorage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
		{
			LiveStorage->UnregisterQuery(TopLevelQueryHandle);
		}
		TopLevelQueryHandle = InvalidQueryHandle;
	}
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
		const FString LookupKey = NormalizeVersePathForLookup(Text);
		const RowHandle Row = Storage->LookupMappedRow(
			VersePathMappingDomain, FMapKeyView(FStringView(LookupKey)));
		if (!Storage->IsRowAvailable(Row))
		{
			NewState = EValidationState::NotFound;
		}
		else if (!Storage->HasColumns<FVersePathKindModuleTag>(Row)
			&& !Storage->HasColumns<FVersePathKindDomainTag>(Row))
		{
			NewState = EValidationState::NotModuleOrDomain;
		}
		else if (IsRowAcceptable.IsBound() && !IsRowAcceptable.Execute(Row))
		{
			NewState = EValidationState::Duplicate;
		}
		else
		{
			NewState = EValidationState::Valid;
			NewRow = Row;
		}
	}

	const bool bRowChanged = (NewRow != CurrentLeafRow);
	ValidationState = NewState;

	if (bFireDelegateOnChange)
	{
		CurrentLeafRow = NewRow;
		if (bRowChanged)
		{
			OnPathChanged.ExecuteIfBound(CurrentLeafRow);
		}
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
	using namespace UE::Editor::DataStorage::Queries;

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
		// Root level: enumerate all module and domain rows that have no ChildOf parent.
		// Top-level rows are almost always modules (e.g. "/game"), with domains also possible.
		if (TopLevelQueryHandle == InvalidQueryHandle || ChildOfHandle == InvalidRelationTypeHandle)
		{
			return;
		}

		// Collect handles inside the callback; ICoreProvider calls are not allowed there.
		FMemMark Mark(FMemStack::Get());
		constexpr int32 RowHandlesPerPage = 1024;
		TPagedArray<RowHandle, sizeof(RowHandle) * RowHandlesPerPage, TMemStackAllocator<>> Candidates;
		Storage->RunQuery(TopLevelQueryHandle,
			[&Candidates](const FQueryDescription&, IDirectQueryContext& Ctx)
			{
				Candidates.Append(Ctx.GetRowHandles());
			});

		for (const RowHandle Row : Candidates)
		{
			// Only include true top-level rows (no parent in the ChildOf relation).
			if (Storage->IsRowAvailable(Storage->GetRelationObject(ChildOfHandle, Row)))
			{
				continue;
			}
			FString Path = GetVersePathStringForRow(*Storage, Row);
			if (Path.IsEmpty())
			{
				continue;
			}
			// Paths at this level are "/SegmentName". Strip the leading '/' to filter.
			// Use FStringView::StartsWith against PartialSeg's view to avoid a per-candidate
			// FString allocation just for the comparison.
			const FStringView SegName(Path.GetCharArray().GetData() + 1, Path.Len() - 1);
			if (PartialSeg.IsEmpty()
				|| SegName.StartsWith(FStringView(PartialSeg), ESearchCase::IgnoreCase))
			{
				OutSuggestions.Add(MoveTemp(Path));
			}
		}
	}
	else
	{
		// Non-root: look up the parent row and enumerate its direct children via VersePathChildOf.
		if (ChildOfHandle == InvalidRelationTypeHandle)
		{
			return;
		}
		
		const FString ParentLookupKey = NormalizeVersePathForLookup(ParentPath);
		const RowHandle ParentRow = Storage->LookupMappedRow(
			VersePathMappingDomain, FMapKeyView(FStringView(ParentLookupKey)));
		if (!Storage->IsRowAvailable(ParentRow))
		{
			return;
		}

		Storage->ForEachRelationSubject(ChildOfHandle, ParentRow,
			[&](const RowHandle ChildRow)
			{
				const FVersePathNameSegmentColumn* Seg =
					Storage->GetColumn<FVersePathNameSegmentColumn>(ChildRow);
				if (Seg == nullptr)
				{
					return;
				}
				const FString ChildSeg = Seg->NameSegment.ToString();
				if (PartialSeg.IsEmpty()
					|| ChildSeg.StartsWith(PartialSeg, ESearchCase::IgnoreCase))
				{
					FString ChildPath = GetVersePathStringForRow(*Storage, ChildRow);
					if (!ChildPath.IsEmpty())
					{
						OutSuggestions.Add(MoveTemp(ChildPath));
					}
				}
			});
	}

	OutSuggestions.Sort();
}

EVisibility SVersePathBuilderWidget::GetWarningVisibility() const
{
	return (ValidationState == EValidationState::NotFound
			|| ValidationState == EValidationState::NotModuleOrDomain
			|| ValidationState == EValidationState::Duplicate)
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
	case EValidationState::Duplicate:
		return LOCTEXT("Warning_Duplicate",
			"This verse path is already used by another scope grant.");
	default:
		return FText::GetEmpty();
	}
}

#undef LOCTEXT_NAMESPACE
