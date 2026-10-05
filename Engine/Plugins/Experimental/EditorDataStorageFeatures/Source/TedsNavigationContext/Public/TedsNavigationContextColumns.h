// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "DataStorage/CommonTypes.h"
#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TedsNavigationContextColumns.generated.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
}

namespace UE::Editor::DataStorage::NavigationContext
{
	/** Represents a place that has been navigated to. Many views can observe the same location. */
	static const FName NavigationLocationTableName = "NavigationLocation";

	/** Allows for data rows to be mapped & discovered by their full path strings. */
	static const FName NavigationTargetMappingDomain = "NavigationTarget";
	
	/** Represents a thread of views into specific locations. */
	static const FName ViewScopeTableName = "ViewScopeTable";
	
	/** A specific history context of view scopes. */
	static const FName NavigationContextTableName = "NavigationContext";
	
	/** A relation where the subject is represented or edited by the object */
	static const FName ViewedByRelationName = "NavigationContext.ViewedBy";
	
	struct FMetadataKeys
	{
		/** Provides the view row that is presenting a target */
		static const inline FName ViewRow = "ViewRow";
		
		/** Provides the location row that shadows a target */
		static const inline FName LocationRow = "LocationRow";
	};
	
	class INavigationViewFactory
	{
	public:
		virtual ~INavigationViewFactory() = default;
		
		virtual RowHandle GetViewRowForPath(ICoreProvider& DataStorage, const FString& Path) = 0;
	};
	
	class INavigationLocationFactory
	{
	public:
		virtual ~INavigationLocationFactory() = default;
	
		virtual RowHandle GetLocationRowForPath(ICoreProvider& DataStorage, const FString& Path) = 0;
	};
	
	// Placeholder for a more integrated, TEDS-native change notification system
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRowChanged, RowHandle);
}

/**
 * Holds the current navigation history state, allowing for going forward and backward
 */
USTRUCT()
struct FNavigationHistoryColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	/**
	 * The view scope that is currently being viewed.
	 * History items are a linked list via @see FNavigationHistoryLinkColumn.
	 */
	UPROPERTY()
	FTedsRowHandle Current;

	/** How far back history goes, including the current item. */
	UPROPERTY()
	int32 HistoryLength = 0;
};

/**
 * Holds a target purpose that dependent views can be created from.
 */
USTRUCT()
struct FNavigationTargetPurposeColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	UE::Editor::DataStorage::IUiProvider::FPurposeID TargetPurpose;
};

/**
 * Represents a navigational chain of several points together
 */
USTRUCT()
struct FNavigationViewScopeColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	/** Points to NavigationLocation rows */
	UPROPERTY()
	TArray<FTedsRowHandle> Locations;
	
	UPROPERTY()
	FTedsRowHandle CurrentLocation;
};

/**
 * Chains view scope rows into the doubly linked list that makes up a navigation history.
 * @see TedsNavigationContextLinks.h for the shared traversal and chained removal.
 */
USTRUCT()
struct FNavigationHistoryLinkColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FTedsRowHandle Previous;

	UPROPERTY()
	FTedsRowHandle Next;
};

/**
 * Represents a path that has been navigated to.
 */
USTRUCT()
struct FNavigationPathColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	UPROPERTY()
	FString FullPath;
	
	// TODO: This could just be pairs of indices into the full path.
	UPROPERTY()
	TArray<FString> PathSegments;
};

/**
 * A temporary change handler until a generic, TEDS-wide change event handler can exist.
 */
USTRUCT()
struct FOnNavigationRowChangedColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TSharedRef<UE::Editor::DataStorage::NavigationContext::FOnRowChanged> OnRowChanged =
		MakeShared<UE::Editor::DataStorage::NavigationContext::FOnRowChanged>();
};
