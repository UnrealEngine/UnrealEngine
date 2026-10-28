// Copyright Epic Games, Inc. All Rights Reserved.

#include "TedsNavigationContextController.h"

#include "TedsNavigationContext.h"
#include "TedsNavigationContextColumns.h"
#include "TedsNavigationContextFactory.h"
#include "TedsNavigationContextLinks.h"
#include "TedsNavigationContextModule.h"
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

FPathInfo GetPathInfo(const FNavigationPathColumn& Source)
{
	FPathInfo Result;
	Result.FullPath = Source.FullPath;
	Result.PathSegments = Source.PathSegments;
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

// For now, the context is not necessary, but it is anticipated
RowHandle ResolveTarget(ICoreProvider* DataStorage, RowHandle ContextRow, const FPathInfo& Path)
{
	FMapKey Key(Path.FullPath);
	
	RowHandle Target = DataStorage->LookupMappedRow(NavigationTargetMappingDomain, Key);
	if (DataStorage->IsRowAvailable(Target))
	{
		return Target;
	}
	
	Target = FTedsNavigationContextModule::GetChecked().ResolveTargetPath(DataStorage, Path);
	if (DataStorage->IsRowAvailable(Target))
	{
		IncorporateTarget(DataStorage, Target, Path);
	
		return Target;
	}
	
	return InvalidRowHandle;
}

void IncorporateTarget(ICoreProvider* DataStorage, RowHandle TargetRow, const FPathInfo& Path)
{
	const FMapKey Key(Path.FullPath);
	
	const RowHandle Existing = DataStorage->LookupMappedRow(NavigationTargetMappingDomain, Key);
	if (Existing != InvalidRowHandle)
	{
		if (DataStorage->IsRowAvailable(Existing))
		{
			constexpr bool bAllowOverwrites = false;
			if constexpr (!bAllowOverwrites)
			{
				return;
			}
			else
			{
				DataStorage->RemoveRowMapping(NavigationTargetMappingDomain, Key);
			}
		}
		else
		{
			DataStorage->RemoveRowMapping(NavigationTargetMappingDomain, Key);
		}
	}

	DataStorage->MapRow(NavigationTargetMappingDomain, Key, TargetRow);
	
	DataStorage->AddColumn(TargetRow, FNavigationPathColumn {
		.FullPath = Path.FullPath,
		.PathSegments = Path.PathSegments
	});
}

void DropTarget(ICoreProvider* DataStorage, RowHandle TargetRow)
{
	if (FNavigationPathColumn* PathColumn = DataStorage->GetColumn<FNavigationPathColumn>(TargetRow))
	{
		const FMapKey Key(PathColumn->FullPath);
		if (DataStorage->LookupMappedRow(NavigationTargetMappingDomain, Key) == TargetRow)
		{
			DataStorage->RemoveRowMapping(NavigationTargetMappingDomain, Key);
		}
		
		DataStorage->RemoveColumn<FNavigationPathColumn>(TargetRow);
	}
}

RowHandle GetViewRelationshipRowForTarget(ICoreProvider* DataStorage, RowHandle ContextRow, RowHandle TargetRow)
{
	RelationTypeHandle RelationType = DataStorage->FindRelationType(ViewedByRelationName);
	if (RelationType == InvalidRelationTypeHandle)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "No navigation relation found");
		return InvalidRowHandle;
	}

	RowHandle RelationRow = DataStorage->FindRelation(RelationType, TargetRow, ContextRow);
	if (RelationRow == InvalidRowHandle)
	{
		RelationRow = DataStorage->CreateRelation(RelationType, TargetRow, ContextRow);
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
		UE_LOGF(LogTedsNavigationContext, Log, "Found scope: %llu", ScopeRow.AsNumber());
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
		TargetRow = ResolveTarget(DataStorage, Row, GetPathInfo(Args.TargetPath));
		if (TargetRow == InvalidRowHandle)
		{
			UE_LOGF(LogTedsNavigationContext, Error, "Could not get a target row from \"%ls\"", *Args.TargetPath);
			return InvalidRowHandle;
		}

		UE_LOGF(LogTedsNavigationContext, Verbose, "Found %llu for \"%ls\"", TargetRow.AsNumber(), *Args.TargetPath);
	}
	
	if (!DataStorage->IsRowAvailable(TargetRow))
	{
		UE_LOGF(LogTedsNavigationContext, Error, "Pushed an invalid target row into a navigation controller");
		return InvalidRowHandle;
	}
	
	FNavigationHistoryColumn* History = GetHistory();
	if (!History)
	{
		UE_LOGF(LogTedsNavigationContext, Error, "No history column found!");
		return InvalidRowHandle;
	}
	
	UE_LOGF(LogTedsNavigationContext, Verbose, "Navigating to target: %llu", TargetRow.AsNumber());
	
	const FNavigationViewScopeColumn* CurrentScope = GetCurrentViewScope();
	
	TOptional<FNavigationViewScopeColumn> NextScope;
	
	if (CurrentScope)
	{
		if (CurrentScope->CurrentTarget == TargetRow)
		{
			UE_LOGF(LogTedsNavigationContext, Verbose, "  Target already selected.");
			// No need to do anything, that view is already selected
			return History->Current;
		}
		
		const int32 ExistingIndex = CurrentScope->Targets.IndexOfByPredicate([TargetRow](const FTedsRowHandle& Handle) { return Handle == TargetRow; });
		if (ExistingIndex >= 0)
		{
			NextScope = FNavigationViewScopeColumn {
				.Targets = CurrentScope->Targets,
				.CurrentTarget = { TargetRow }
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
				if (RelativeHandle != FTedsRowHandle{} && CurrentScope->Targets.Contains(RelativeHandle))
				{
					return RelativeHandle;
				}
				return CurrentScope->CurrentTarget;
			}();
			
			const int32 TargetIndex = CurrentScope->Targets.Find(RelativeTarget);
			if (!ensure(TargetIndex != INDEX_NONE))
			{
				return InvalidRowHandle;
			}
			
			TArray<FTedsRowHandle> Rows;
			
			NextScope = FNavigationViewScopeColumn {
				.CurrentTarget = { TargetRow }
			};
			
			switch (Args.Direction)
			{
			// TODO: the rest
			case EViewDirection::Left:
				NextScope->Targets.Reserve(CurrentScope->Targets.Num() + 1);
				NextScope->Targets.Append(CurrentScope->Targets);
				NextScope->Targets.Insert(FTedsRowHandle(TargetRow), TargetIndex);
				break;
			case EViewDirection::Right:
			default:
				NextScope->Targets.Reserve(TargetIndex + 2);
				NextScope->Targets.Append(CurrentScope->Targets.GetData(), TargetIndex + 1);
				NextScope->Targets.Add(FTedsRowHandle(TargetRow));
				break;
			}
		}
		else
		{
			NextScope = FNavigationViewScopeColumn {
				.Targets = { FTedsRowHandle(TargetRow) },
				.CurrentTarget = { TargetRow }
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
		
		UE_LOGF(LogTedsNavigationContext, VeryVerbose, "Creating view scope %llu. Current: %llu", NewViewScopeRow.AsNumber(), ViewScope->CurrentTarget.AsNumber());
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
