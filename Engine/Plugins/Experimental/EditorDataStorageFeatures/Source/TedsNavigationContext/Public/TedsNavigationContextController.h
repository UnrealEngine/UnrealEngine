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
	
	UE_API bool IsValid() const;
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

UE_API FPathInfo GetPathInfo(const FString& Source);
UE_API FPathRelation GetRelation(const FPathInfo& Context, const FPathInfo& Other);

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

UE_API RowHandle FindNavigationContext(const TSharedRef<SWidget>& SourceWidget);
UE_API RowHandle FindNavigationContext(ICoreProvider* DataStorage, const TSharedRef<SWidget>& SourceWidget);

/**
 * Finds a Navigation Context Row the widget's ancestry and executes the navigation request.
 * @param DataStorage The active TEDS core provider.
 * @param SourceWidget The widget to start the search from.
 * @param NavigationArgs The details of the navigation request.
 * @return The result of the navigation request or InvalidRowHandle if valid context could not be found.
 */
UE_API RowHandle NavigateTo(ICoreProvider* DataStorage, const TSharedRef<SWidget>& SourceWidget, const FNavigateArgs& NavigationArgs = {});

/**
 * Finds a Navigation Context Row the widget's ancestry and executes the navigation request.
 * @param SourceWidget The widget to start the search from.
 * @param NavigationArgs The details of the navigation request.
 * @return The result of the navigation request or InvalidRowHandle if valid context could not be found.
 */
UE_API RowHandle NavigateTo(const TSharedRef<SWidget>& SourceWidget, const FNavigateArgs& NavigationArgs = {});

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