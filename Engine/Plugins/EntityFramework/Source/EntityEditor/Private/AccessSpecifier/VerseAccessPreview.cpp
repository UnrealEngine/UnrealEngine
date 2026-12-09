// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AccessSpecifier/VerseAccessPreview.h"

#include "AccessSpecifier/VerseAccessSpecifierWidgets.h"
#include "AccessSpecifier/VerseAccessUtil.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "ISolarisEditorModule.h"
#include "IVerseAccessSpecifierProvider.h"
#include "TedsTableViewerUtils.h"
#include "TedsVersePathRegistry.h"

UE_DEFINE_ERROR_MODULE(UE::EntityEditor::AccessSpecifier);
UE_DEFINE_ERROR(UE::EntityEditor::AccessSpecifier, ScopeRowUnavailable);

namespace UE::EntityEditor::AccessSpecifier::Private
{
	const FVerseAccessPreviewMarkedColumn* FindAccessPreviewMark(const UE::Editor::DataStorage::ICoreProvider& Storage, FTedsRowHandle Row)
	{
		return Storage.IsRowAvailable(Row) ? Storage.GetColumn<FVerseAccessPreviewMarkedColumn>(Row) : nullptr;
	}

	// Domains include path segments with no Verse definition of their own, such as a creator's top-level path
	bool CanPreviewScopedFrom(const UE::Editor::DataStorage::ICoreProvider& Storage, FTedsRowHandle Row)
	{
		using namespace UE::Editor::DataStorage;

		const EVersePathKind Kind = GetVersePathKind(Storage, Row).GetValueOr(EVersePathKind::Undetermined);
		return Kind == EVersePathKind::Module || Kind == EVersePathKind::Domain;
	}
}

bool UE::EntityEditor::AccessSpecifier::IsAccessPreviewAvailable(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle ScopeRow)
{
	return ISolarisEditorModule::IsModuleLoaded()
		&& ISolarisEditorModule::Get().GetHasEpicDeveloperPermission()
		&& AreAccessSpecifiersEnforced(Storage, ScopeRow);
}

TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> UE::EntityEditor::AccessSpecifier::GetAccessPreview(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle ScopeRow)
{
	if (!Storage.IsRowAvailable(ScopeRow))
	{
		return MakeError(ScopeRowUnavailable(ScopeRow.AsNumber()));
	}

	const FVerseAccessPreviewColumn* Published = Storage.GetScopeData<FVerseAccessPreviewColumn>(ScopeRow);
	if (Published == nullptr || !IsAccessPreviewAvailable(Storage, ScopeRow))
	{
		return MakeValue();
	}

	// Verse path rows can be removed, or change kind in place when recompiled, after the preview was published
	FVerseAccessPreviewColumn AccessPreview = *Published;
	const bool bCanPreviewFromRow = AccessPreview.Mode == EVerseAccessPreviewMode::Scoped
		? Private::CanPreviewScopedFrom(Storage, AccessPreview.PreviewVerseRow)
		: Storage.IsRowAvailable(AccessPreview.PreviewVerseRow);
	if (!bCanPreviewFromRow)
	{
		AccessPreview.PreviewVerseRow = FTedsRowHandle{};
	}
	return MakeValue(MoveTemp(AccessPreview));
}

TValueOrError<void, UE::UnifiedError::FError> UE::EntityEditor::AccessSpecifier::SetAccessPreview(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle ScopeRow,
	const FVerseAccessPreviewColumn& AccessPreview)
{
	if (!Storage.IsRowAvailable(ScopeRow))
	{
		return MakeError(ScopeRowUnavailable(ScopeRow.AsNumber()));
	}

	// PreviewVerseRow follows the mode
	FVerseAccessPreviewColumn NewAccessPreview = AccessPreview;
	switch (NewAccessPreview.Mode)
	{
	case EVerseAccessPreviewMode::None:
	{
		NewAccessPreview.PreviewVerseRow = FTedsRowHandle{};
		break;
	}
	case EVerseAccessPreviewMode::Public:
	{
		TValueOrError<FTedsRowHandle, UE::UnifiedError::FError> RootRow = GetVersePathRootRow(Storage);
		if (RootRow.HasError())
		{
			return MakeError(RootRow.StealError());
		}
		NewAccessPreview.PreviewVerseRow = RootRow.GetValue();
		break;
	}
	case EVerseAccessPreviewMode::Scoped:
	{
		const FTedsRowHandle ScopedVerseRow = NewAccessPreview.ScopedVerseRow;
		NewAccessPreview.PreviewVerseRow = Private::CanPreviewScopedFrom(Storage, ScopedVerseRow) ? ScopedVerseRow : FTedsRowHandle{};
		break;
	}
	default:
	{
		checkNoEntry();
		break;
	}
	}

	// Skip the write when ScopeRow's own setting is unchanged, or nothing publishes one and the new one is the default
	const FVerseAccessPreviewColumn* Published = Storage.GetColumn<FVerseAccessPreviewColumn>(ScopeRow);
	const bool bUnchanged = Published != nullptr
		? *Published == NewAccessPreview
		: Storage.GetScopeData<FVerseAccessPreviewColumn>(ScopeRow) == nullptr && NewAccessPreview == FVerseAccessPreviewColumn();
	if (!bUnchanged)
	{
		Storage.SetScopeData<FVerseAccessPreviewColumn>(ScopeRow, MoveTemp(NewAccessPreview));
	}
	return MakeValue();
}

UE::Editor::DataStorage::FVerseAccessDecision UE::EntityEditor::AccessSpecifier::GetAccessPreviewDecision(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle EditingContextRow,
	FTedsRowHandle Row,
	const FVerseAccessPreviewColumn& AccessPreview)
{
	if (!AccessPreview.IsPreviewActive())
	{
		return UE::Editor::DataStorage::FVerseAccessDecision{ .bAllowed = true };
	}
	return CanReachValueFieldFromScope(Storage, EditingContextRow, Row, EVisibleAs::Supertype, AccessPreview.PreviewVerseRow);
}

void UE::EntityEditor::AccessSpecifier::UpdateCellAccessPreviewMark(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle CellWidgetRow,
	FTedsRowHandle DataRow)
{
	using namespace UE::Editor::DataStorage;

	// Cells sit below their table viewer's widget row, which is related to the scope it shows
	const FTedsRowHandle TableViewerRow = TableViewerUtils::GetTableViewerUiRow(&Storage, CellWidgetRow);
	const FTedsRowHandle ScopeRow = TableViewerRow != FTedsRowHandle{}
		? Storage.GetRelationObject(Storage.FindRelationType(IUiProvider::WidgetScopeRelationName), TableViewerRow)
		: FTedsRowHandle{};
	if (Storage.IsRowAvailable(ScopeRow))
	{
		const TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> AccessPreview = GetAccessPreview(Storage, ScopeRow);
		if (AccessPreview.HasValue() && AccessPreview.GetValue().Visualization == EVerseAccessPreviewVisualization::Mark)
		{
			const FVerseAccessDecision Decision = GetAccessPreviewDecision(Storage, ScopeRow, DataRow, AccessPreview.GetValue());
			if (!Decision.bAllowed)
			{
				SetAccessPreviewMark(Storage, CellWidgetRow, Decision, AccessPreview.GetValue().Mode);
				return;
			}
		}
	}
	ClearAccessPreviewMark(Storage, CellWidgetRow);
}

void UE::EntityEditor::AccessSpecifier::SetAccessPreviewMark(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle Row,
	const UE::Editor::DataStorage::FVerseAccessDecision& Decision,
	EVerseAccessPreviewMode Mode)
{
	if (!Storage.IsRowAvailable(Row))
	{
		return;
	}

	// Updated in place when already marked, so the mark's decorators aren't rebuilt for a new reason or mode
	if (FVerseAccessPreviewMarkedColumn* Mark = Storage.GetColumn<FVerseAccessPreviewMarkedColumn>(Row))
	{
		Mark->Decision = Decision;
		Mark->Mode = Mode;
	}
	else
	{
		Storage.AddColumn(Row, FVerseAccessPreviewMarkedColumn{ .Decision = Decision, .Mode = Mode });
	}
}

void UE::EntityEditor::AccessSpecifier::ClearAccessPreviewMark(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle Row)
{
	if (IsAccessPreviewMarked(Storage, Row))
	{
		Storage.RemoveColumn<FVerseAccessPreviewMarkedColumn>(Row);
	}
}

bool UE::EntityEditor::AccessSpecifier::IsAccessPreviewMarked(
	const UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle Row)
{
	return Storage.IsRowAvailable(Row) && Storage.HasColumns<FVerseAccessPreviewMarkedColumn>(Row);
}

FText UE::EntityEditor::AccessSpecifier::GetAccessPreviewMarkLabel(
	const UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle Row)
{
	const FVerseAccessPreviewMarkedColumn* Mark = Private::FindAccessPreviewMark(Storage, Row);
	return Mark != nullptr ? GetAccessPreviewMarkLabel(Mark->Mode) : FText::GetEmpty();
}

FText UE::EntityEditor::AccessSpecifier::GetAccessPreviewMarkToolTip(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle Row)
{
	const FVerseAccessPreviewMarkedColumn* Mark = Private::FindAccessPreviewMark(Storage, Row);
	return Mark != nullptr ? DescribeAccessDenial(Storage, Mark->Decision) : FText::GetEmpty();
}
