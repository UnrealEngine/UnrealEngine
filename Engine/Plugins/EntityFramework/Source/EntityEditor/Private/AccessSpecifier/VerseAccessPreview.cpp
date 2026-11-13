// Copyright Epic Games, Inc. All Rights Reserved.

#include "AccessSpecifier/VerseAccessPreview.h"

#include "AccessSpecifier/VerseAccessUtil.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "ISolarisEditorModule.h"
#include "IVerseAccessSpecifierProvider.h"
#include "TedsTableViewerUtils.h"

UE_DEFINE_ERROR_MODULE(UE::EntityEditor::AccessSpecifier);
UE_DEFINE_ERROR(UE::EntityEditor::AccessSpecifier, ScopeRowUnavailable);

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

	// A previewed row that has gone away leaves the preview inactive
	FVerseAccessPreviewColumn AccessPreview = *Published;
	if (!Storage.IsRowAvailable(AccessPreview.PreviewVerseRow))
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
	case EVerseAccessPreviewMode::AsPublished:
	{
		NewAccessPreview.PreviewVerseRow = GetVersePathRootRow(Storage);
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

TOptional<UE::Editor::DataStorage::FVerseAccessDecision> UE::EntityEditor::AccessSpecifier::EvaluateCellAccessPreviewMark(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle CellWidgetRow,
	FTedsRowHandle DataRow)
{
	using namespace UE::Editor::DataStorage;

	// Cells sit below their table viewer's widget row, which is related to the scope it shows
	const FTedsRowHandle TableViewerRow = TableViewerUtils::GetTableViewerUiRow(&Storage, CellWidgetRow);
	if (TableViewerRow == FTedsRowHandle{})
	{
		return {};
	}
	const FTedsRowHandle ScopeRow = Storage.GetRelationObject(Storage.FindRelationType(IUiProvider::WidgetScopeRelationName), TableViewerRow);
	if (!Storage.IsRowAvailable(ScopeRow))
	{
		return {};
	}

	const TValueOrError<FVerseAccessPreviewColumn, UE::UnifiedError::FError> AccessPreview = GetAccessPreview(Storage, ScopeRow);
	if (!AccessPreview.HasValue() || AccessPreview.GetValue().Visualization != EVerseAccessPreviewVisualization::Mark)
	{
		return {};
	}

	FVerseAccessDecision Decision = GetAccessPreviewDecision(Storage, ScopeRow, DataRow, AccessPreview.GetValue());
	if (Decision.bAllowed)
	{
		return {};
	}
	return Decision;
}

TOptional<UE::Editor::DataStorage::FVerseAccessDecision> UE::EntityEditor::AccessSpecifier::GetAccessPreviewMark(
	const UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle Row)
{
	if (!Storage.IsRowAvailable(Row))
	{
		return {};
	}
	if (const FVerseAccessPreviewMarkedColumn* Mark = Storage.GetColumn<FVerseAccessPreviewMarkedColumn>(Row))
	{
		return Mark->Decision;
	}
	return {};
}

void UE::EntityEditor::AccessSpecifier::SetAccessPreviewMark(
	UE::Editor::DataStorage::ICoreProvider& Storage,
	FTedsRowHandle Row,
	const TOptional<UE::Editor::DataStorage::FVerseAccessDecision>& Decision)
{
	if (!Storage.IsRowAvailable(Row))
	{
		return;
	}

	if (!Decision.IsSet())
	{
		if (Storage.HasColumns<FVerseAccessPreviewMarkedColumn>(Row))
		{
			Storage.RemoveColumn<FVerseAccessPreviewMarkedColumn>(Row);
		}
		return;
	}

	// Updated in place when already marked, so the mark's decorators aren't rebuilt for a new reason
	if (FVerseAccessPreviewMarkedColumn* Mark = Storage.GetColumn<FVerseAccessPreviewMarkedColumn>(Row))
	{
		Mark->Decision = Decision.GetValue();
	}
	else
	{
		Storage.AddColumn(Row, FVerseAccessPreviewMarkedColumn{ .Decision = Decision.GetValue() });
	}
}
