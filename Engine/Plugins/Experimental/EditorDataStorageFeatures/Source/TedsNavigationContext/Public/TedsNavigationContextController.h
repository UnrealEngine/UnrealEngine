// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "TedsNavigationContextColumns.h"
#include "TedsNavigationContextLinks.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "ProfilingDebugging/HttpTrace.h"

#define UE_API TEDSNAVIGATIONCONTEXT_API

namespace UE::Editor::DataStorage::NavigationContext
{

struct FPathInfo
{
	FString FullPath;
	// In theory, this could just be pairs of indices into the full path, but not worrying about that right now
	TArray<FString> PathSegments;
	
	bool IsValid() const;
};

enum class EViewDirection
{
	Left,
	Right,
};

enum class EPathRelation
{
	None = 0,
	Child = 1,
	Parent = 2,
	Direct = 4,
	
	DirectChild = Child | Direct,
	DirectParent = Parent | Direct
};
ENUM_CLASS_FLAGS(EPathRelation)

struct FPathRelation
{
	EPathRelation Type = EPathRelation::None;
	int32 CommonSteps = 0;
};

FPathInfo GetPathInfo(const FString& Source);
FPathRelation GetRelation(const FPathInfo& Context, const FPathInfo& Other);

TOptional<FPathInfo> GetRowPath(ICoreProvider* DataStorage, RowHandle Row);
RowHandle GetLocationForTargetRow(ICoreProvider* DataStorage, RowHandle TargetRow);
RowHandle GetViewRelationshipRowForLocation(ICoreProvider* DataStorage, RowHandle ContextRow, RowHandle LocationRow);

struct FNavigateArgs
{
	// The path to navigate to. Only applicable if TargetRow is invalid.
	FString TargetPath;
	
	// The target data row or location to view.
	RowHandle TargetRow = InvalidRowHandle;
	
	// The location this is being added relative to.
	RowHandle RelativeTo = InvalidRowHandle;
	
	// The direction the new view will go relative to `RelativeTo`.
	EViewDirection Direction = EViewDirection::Right;
};

class FNavigationController
{
public:
	UE_API FNavigationController(ICoreProvider* InDataStorage, RowHandle InRow);
	
	UE_API FNavigationHistoryColumn* GetHistory() const;
	UE_API RowHandle GetCurrentViewScopeRow() const;
	UE_API const FNavigationViewScopeColumn* GetCurrentViewScope() const;
	
	/*
	 * Returns the row handle of the view scope with the requested row as the current view,
	 * or InvalidRowHandle if navigation could not occur.
	 */
	UE_API RowHandle NavigateTo(const FNavigateArgs& Args = {});
	
	UE_API bool CanGoBack() const;
	UE_API bool CanGoForward() const;

	UE_API RowHandle GoBack();
	UE_API RowHandle GoForward();

private:
	RowHandle ShiftHistory(ELinkDirection Direction);

	void BroadcastChange();

	ICoreProvider* DataStorage = nullptr;
	RowHandle Row = InvalidRowHandle;
};

}

#undef UE_API