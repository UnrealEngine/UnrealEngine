// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsNavigationContextController.h"

#include "TedsNavigationContext.h"
#include "TedsNavigationContextColumns.h"
#include "TedsNavigationContextFactory.h"
#include "TedsNavigationContextLinks.h"
#include "DataStorage/Features.h"
#include "Elements/Framework/TedsSlateMetaData.h"
#include "TedsTypeInfo/Public/Elements/Columns/TedsTypeInfoColumns.h"
#include "Widgets/SWidget.h"


namespace UE::Editor::DataStorage::NavigationContext
{

bool FPathInfo::IsValid() const
{
	return FullPath.Len() > 0 && PathSegments.Num() > 0;
}

FPathInfo GetPathInfo(const FString& Source)
{
	FPathInfo Result;
	
	Result.FullPath = Source;
	Source.ParseIntoArray(Result.PathSegments, TEXT("/"));
	
	return Result;
}

FPathRelation GetRelation(const FPathInfo& Context, const FPathInfo& Other)
{
	FPathRelation Result;
	
	for (; Result.CommonSteps < Context.PathSegments.Num() && Result.CommonSteps < Other.PathSegments.Num(); ++Result.CommonSteps)
	{
		if (Context.PathSegments[Result.CommonSteps] != Other.PathSegments[Result.CommonSteps])
		{
			break;
		}
	}
	
	if (Context.PathSegments.Num() == Result.CommonSteps && Other.PathSegments.Num() > Result.CommonSteps)
	{
		// Context is a parent
		if (Context.PathSegments.Num() + 1 == Other.PathSegments.Num())
		{
			Result.Type = EPathRelation::DirectParent;
		}
		else
		{
			Result.Type = EPathRelation::Parent;
		}
	}
	else if (Other.PathSegments.Num() == Result.CommonSteps && Context.PathSegments.Num() > Result.CommonSteps)
	{
		// Context is a child
		if (Context.PathSegments.Num() == Other.PathSegments.Num() + 1)
		{
			Result.Type = EPathRelation::DirectChild;
		}
		else
		{
			Result.Type = EPathRelation::Child;
		}
	}
	
	return Result;
}

TOptional<FPathInfo> GetRowPath(ICoreProvider* DataStorage, RowHandle Row)
{
	// TODO: This should be replaced with some kind of context-derived setup rather than being hard-coded
	if (const FDataStorageTypeInfoVersePathColumn* VersePathColumn = DataStorage->GetColumn<FDataStorageTypeInfoVersePathColumn>(Row))
	{
		return GetPathInfo(VersePathColumn->VersePath.ToString());
	}

	if (const FDataStorageTypeInfoObjectPathColumn* ObjectPathColumn = DataStorage->GetColumn<FDataStorageTypeInfoObjectPathColumn>(Row))
	{
		return GetPathInfo(ObjectPathColumn->ObjectPath);
	}
	return {};
}

RowHandle GetLocationForTargetRow(ICoreProvider* DataStorage, RowHandle TargetRow)
{
	// A navigable target must resolve to a path; if it doesn't there's nothing to represent as a location.
	TOptional<FPathInfo> PathInfo = GetRowPath(DataStorage, TargetRow);
	if (!PathInfo.IsSet())
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Could not find a path for the target row %llu", TargetRow);
		return InvalidRowHandle;
	}
	
	UE_LOGF(LogTedsNavigationContext, VeryVerbose, "Looking up location for (%llu)\"%ls\"", TargetRow, *PathInfo->FullPath);

	RelationTypeHandle ViewedByRelationHandle = DataStorage->FindRelationType(ViewedByRelationName);
	if (ViewedByRelationHandle == InvalidRelationTypeHandle)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "ViewedByRelation not found!");
		return InvalidRowHandle;
	}

	const RowHandle ExistingLocation = DataStorage->GetRelationObject(ViewedByRelationHandle, TargetRow);
	if (DataStorage->IsRowAvailable(ExistingLocation))
	{
		return ExistingLocation;
	}

	const TableHandle LocationTable = DataStorage->FindTable(NavigationLocationTableName);
	if (LocationTable == InvalidTableHandle)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "No navigation location table found!");
		return InvalidRowHandle;
	}
	
	const RowHandle LocationRow = DataStorage->AddRow(LocationTable, [DataStorage, &PathInfo](RowHandle Row)
	{
		DataStorage->AddColumn(Row, FNavigationPathColumn
		{
			.FullPath = PathInfo->FullPath,
			.PathSegments = PathInfo->PathSegments
		});
	});
	
	UE_LOGF(LogTedsNavigationContext, Verbose, "Making new location for %ls: %llu", *PathInfo->FullPath, LocationRow);

	DataStorage->CreateRelation(ViewedByRelationHandle, TargetRow, LocationRow);

	return LocationRow;
}

RowHandle GetViewRelationshipRowForLocation(ICoreProvider* DataStorage, RowHandle ContextRow, RowHandle LocationRow)
{
	RelationTypeHandle RelationType = DataStorage->FindRelationType(ViewedByRelationName);
	if (RelationType == InvalidRelationTypeHandle)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "No navigation relation found");
		return InvalidRowHandle;
	}

	RowHandle RelationRow = DataStorage->FindRelation(RelationType, LocationRow, ContextRow);
	if (RelationRow == InvalidRowHandle)
	{
		RelationRow = DataStorage->CreateRelation(RelationType, LocationRow, ContextRow);
	}
	
	return RelationRow;
}

RowHandle FindNavigationContext(const TSharedRef<SWidget>& SourceWidget)
{
	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		return FindNavigationContext(Storage, SourceWidget);
	}
	return InvalidRowHandle;
}

RowHandle FindNavigationContext(ICoreProvider* DataStorage, const TSharedRef<SWidget>& SourceWidget)
{
	RelationTypeHandle RelationHandle = DataStorage->FindRelationType(IUiProvider::WidgetScopeRelationName);
	if (!DataStorage->IsValidRelationType(RelationHandle))
	{
		return InvalidRowHandle;
	}

	return FindTedsMetadata(*DataStorage, SourceWidget, [DataStorage, RelationHandle](RowHandle WidgetRow)
	{
		const RowHandle ScopeRow = DataStorage->GetRelationObject(RelationHandle, WidgetRow);
		UE_LOGF(LogTedsNavigationContext, Log, "Found scope: %llu", ScopeRow);
		if (DataStorage->HasColumns<FNavigationHistoryColumn>(ScopeRow))
		{
			return ScopeRow;
		}
		UE_LOGF(LogTedsNavigationContext, Warning, "No history!");
		return InvalidRowHandle;
	});
}

RowHandle NavigateTo(const TSharedRef<SWidget>& SourceWidget, const FNavigateArgs& NavigationArgs)
{
	if (ICoreProvider* Storage = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName))
	{
		return NavigateTo(Storage, SourceWidget, NavigationArgs);
	}
	return InvalidRowHandle;
}

RowHandle NavigateTo(ICoreProvider* DataStorage, const TSharedRef<SWidget>& SourceWidget, const FNavigateArgs& NavigationArgs)
{
	RowHandle ContextRow = FindNavigationContext(DataStorage, SourceWidget);
	if (DataStorage->IsRowAvailable(ContextRow))
	{
		FNavigationController Controller(DataStorage, ContextRow);
		return Controller.NavigateTo(NavigationArgs);
	}
	
	UE_LOGF(LogTedsNavigationContext, Warning, "Could not navigate. No navigation context found in the widget tree.");
	return InvalidRowHandle;
}

FNavigationController::FNavigationController(ICoreProvider* InDataStorage, RowHandle InRow)
	: DataStorage(InDataStorage)
	, Row(InRow)
{
}

FNavigationHistoryColumn* FNavigationController::GetHistory() const
{
	if (DataStorage && DataStorage->IsRowAvailable(Row))
	{
		return DataStorage->GetColumn<FNavigationHistoryColumn>(Row);
	}
	return nullptr;
}

RowHandle FNavigationController::GetCurrentViewScopeRow() const
{
	if (const FNavigationHistoryColumn* History = GetHistory())
	{
		if (DataStorage->IsRowAvailable(History->Current))
		{
			return History->Current;
		}
	}
	return InvalidRowHandle;
}

const FNavigationViewScopeColumn* FNavigationController::GetCurrentViewScope() const
{
	const RowHandle ViewScopeRow = GetCurrentViewScopeRow();
	if (ViewScopeRow != InvalidRowHandle)
	{
		return DataStorage->GetColumn<FNavigationViewScopeColumn>(ViewScopeRow);
	}
	return nullptr;
}

// TODO: This is absolutely placeholder. Something needs to provide a Path -> Target resolution mechanism. 
static RowHandle FindRowForPath(ICoreProvider* DataStorage, const FString& Path)
{
	using namespace UE::Editor::DataStorage::Queries;

	if (!DataStorage || Path.IsEmpty())
	{
		return InvalidRowHandle;
	}
	
	return DataStorage->LookupMappedRow(NavigationTargetMappingDomain, FMapKey(Path));
}

RowHandle FNavigationController::NavigateTo(const FNavigateArgs& Args)
{
	if (!DataStorage)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Navigation Controller has no data storage!");
		return InvalidRowHandle;
	}
	
	RowHandle TargetRow = Args.TargetRow;
	
	if (TargetRow == InvalidRowHandle && !Args.TargetPath.IsEmpty())
	{
		TargetRow = FindRowForPath(DataStorage, Args.TargetPath);
		if (TargetRow == InvalidRowHandle)
		{
			UE_LOGF(LogTedsNavigationContext, Error, "Could not get a target row from \"%ls\"", *Args.TargetPath);
			return InvalidRowHandle;
		}
		
		UE_LOGF(LogTedsNavigationContext, Verbose, "Found %llu for \"%ls\"", TargetRow, *Args.TargetPath);
	}
	
	if (!DataStorage->IsRowAvailable(TargetRow))
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Pushed an invalid target row into a navigation controller");
		return InvalidRowHandle;
	}
	
	// Allow the target to just be an existing location
	const RowHandle LocationRow = [this, TargetRow]
	{
		FTableInfoView TableInfo = DataStorage->GetTableInfo(NavigationLocationTableName);
		if (TableInfo.Type != ETableType::Invalid && TableInfo.IdTag)
		{
			const TArray<const UScriptStruct*, TInlineAllocator<1>> Tags = { TableInfo.IdTag };
			if (DataStorage->HasColumns(TargetRow, Tags))
			{
				return TargetRow;
			}
		}
		return GetLocationForTargetRow(DataStorage, TargetRow);
	}();
	
	if (!DataStorage->IsRowAvailable(LocationRow))
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Could not derive a location for %llu", TargetRow);
		return InvalidRowHandle;
	}
	
	FNavigationHistoryColumn* History = GetHistory();
	if (!History)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "No history column found!");
		return InvalidRowHandle;
	}
	
	UE_LOGF(LogTedsNavigationContext, Verbose, "Navigating to location: %llu", LocationRow);
	
	const FNavigationViewScopeColumn* CurrentScope = GetCurrentViewScope();
	
	TOptional<FNavigationViewScopeColumn> NextScope;
	
	if (CurrentScope)
	{
		if (CurrentScope->CurrentLocation == LocationRow)
		{
			UE_LOGF(LogTedsNavigationContext, Verbose, "  Location already selected.");
			// No need to do anything, that view is already selected
			return History->Current;
		}
		
		const int32 ExistingIndex = CurrentScope->Locations.IndexOfByPredicate([LocationRow](const FTedsRowHandle& Handle) { return Handle == LocationRow; });
		if (ExistingIndex >= 0)
		{
			NextScope = FNavigationViewScopeColumn {
				.Locations = CurrentScope->Locations,
				.CurrentLocation = { LocationRow }
			};
		}
	}
	
	if (!NextScope.IsSet())
	{
		if (CurrentScope)
		{
			const FTedsRowHandle RelativeTarget = [&Args, CurrentScope]
			{
				FTedsRowHandle RelativeHandle = { Args.RelativeTo };
				if (RelativeHandle.IsValid() && CurrentScope->Locations.Contains(RelativeHandle))
				{
					return RelativeHandle;
				}
				return CurrentScope->CurrentLocation;
			}();
			
			const int32 TargetIndex = CurrentScope->Locations.Find(RelativeTarget);
			if (!ensure(TargetIndex != INDEX_NONE))
			{
				return InvalidRowHandle;
			}
			
			TArray<FTedsRowHandle> Rows;
			
			NextScope = FNavigationViewScopeColumn {
				.CurrentLocation = { LocationRow }
			};
			
			switch (Args.Direction)
			{
			// TODO: the rest
			case EViewDirection::Left:
				NextScope->Locations.Reserve(CurrentScope->Locations.Num() + 1);
				NextScope->Locations.Append(CurrentScope->Locations);
				NextScope->Locations.Insert(FTedsRowHandle(LocationRow), TargetIndex);
				break;
			case EViewDirection::Right:
			default:
				NextScope->Locations.Reserve(TargetIndex + 2);
				NextScope->Locations.Append(CurrentScope->Locations.GetData(), TargetIndex + 1);
				NextScope->Locations.Add(FTedsRowHandle(LocationRow));
				break;
			}
		}
		else
		{
			NextScope = FNavigationViewScopeColumn {
				.Locations = { FTedsRowHandle(LocationRow) },
				.CurrentLocation = { LocationRow }
			};
		}
	}
	
	const TableHandle ViewScopeTable = DataStorage->FindTable(ViewScopeTableName);
	if (ViewScopeTable == InvalidTableHandle)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "No view scope table found!");
		return InvalidRowHandle;
	}
	
	RowHandle NewViewScopeRow = DataStorage->AddRow(ViewScopeTable);
	if (FNavigationViewScopeColumn* ViewScope = DataStorage->GetColumn<FNavigationViewScopeColumn>(NewViewScopeRow))
	{
		*ViewScope = NextScope.GetValue();
		
		UE_LOGF(LogTedsNavigationContext, VeryVerbose, "Creating view scope %llu. Current: %llu", NewViewScopeRow, ViewScope->CurrentLocation.RowHandle);
	}
	
	const RowHandle PreviousViewScopeRow = History->Current;

	if (PreviousViewScopeRow != InvalidRowHandle)
	{
		// Clean up any "next" history items.
		const int32 TruncatedCount = RemoveLinkedRows(*DataStorage, PreviousViewScopeRow, {
			.Directions = ELinkDirectionSet::Next,
			.bIncludeStartRow = false
		});
	
		if (TruncatedCount > 0)
		{
			UE_LOGF(LogTedsNavigationContext, VeryVerbose, "Truncated %i forward view scope(s)", TruncatedCount);
		}
	}
	
	// Splice the new scope in after the one it was navigated from.
	if (FNavigationHistoryLinkColumn* NewLink = DataStorage->GetColumn<FNavigationHistoryLinkColumn>(NewViewScopeRow))
	{
		NewLink->Previous = PreviousViewScopeRow;
		NewLink->Next = InvalidRowHandle;
	}
	if (PreviousViewScopeRow != InvalidRowHandle)
	{
		if (FNavigationHistoryLinkColumn* PreviousLink = DataStorage->GetColumn<FNavigationHistoryLinkColumn>(PreviousViewScopeRow))
		{
			PreviousLink->Next = NewViewScopeRow;
		}
	}

	// Re-fetch rather than reusing the column from before the row was added and the truncated ones were
	// removed, since a structural change can move a column's address.
	History = GetHistory();
	if (!History)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "History column disappeared while navigating!");
		return InvalidRowHandle;
	}

	History->Current = NewViewScopeRow;
	++History->HistoryLength;

	BroadcastChange();
	
	return NewViewScopeRow;
}

bool FNavigationController::CanGoBack() const
{
	RowHandle CurrentViewScope = GetCurrentViewScopeRow();
	if (CurrentViewScope != InvalidRowHandle)
	{
		if (const FNavigationHistoryLinkColumn* Column = DataStorage->GetColumn<FNavigationHistoryLinkColumn>(CurrentViewScope))
		{
			return Column->Previous != InvalidRowHandle;
		} 
	}
	return false;
}

bool FNavigationController::CanGoForward() const
{
	RowHandle CurrentViewScope = GetCurrentViewScopeRow();
	if (CurrentViewScope != InvalidRowHandle)
	{
		if (const FNavigationHistoryLinkColumn* Column = DataStorage->GetColumn<FNavigationHistoryLinkColumn>(CurrentViewScope))
		{
			return Column->Next != InvalidRowHandle;
		} 
	}
	return false;
}

RowHandle FNavigationController::GoBack()
{
	return ShiftHistory(ELinkDirection::Previous);
}

RowHandle FNavigationController::GoForward()
{
	return ShiftHistory(ELinkDirection::Next);
}

RowHandle FNavigationController::ShiftHistory(ELinkDirection Direction)
{
	if (!DataStorage)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Navigation Controller has no data storage!");
		return InvalidRowHandle;
	}
	
	RowHandle CurrentHistory = GetCurrentViewScopeRow();
	if (CurrentHistory == InvalidRowHandle)
	{
		return InvalidRowHandle;
	}

	const RowHandle AdjacentViewScopeRow = GetLinkedRow(*DataStorage, CurrentHistory, Direction);
	if (AdjacentViewScopeRow == InvalidRowHandle)
	{
		return InvalidRowHandle;
	}

	FNavigationHistoryColumn* History = GetHistory();
	if (!History)
	{
		return InvalidRowHandle;
	}

	History->Current = AdjacentViewScopeRow;
	// Shift history length in sequence.
	History->HistoryLength += Direction == ELinkDirection::Next ? 1 : -1;
	
	BroadcastChange();

	return AdjacentViewScopeRow;
}

void FNavigationController::BroadcastChange()
{
	if (!DataStorage)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Navigation Controller has no data storage!");
		return;
	}

	if (FOnNavigationRowChangedColumn* OnRowChangedColumn = DataStorage->GetColumn<FOnNavigationRowChangedColumn>(Row))
	{
		// Ensure the delegate stays alive while being processed
		const TSharedRef<FOnRowChanged> OnRowChanged = OnRowChangedColumn->OnRowChanged;
		OnRowChanged->Broadcast(Row);
	}
}

}
