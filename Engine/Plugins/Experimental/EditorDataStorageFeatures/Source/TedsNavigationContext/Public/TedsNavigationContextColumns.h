// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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

		/** For the navigation bar: the name of the Slate style set its style is found in. Needs Style too. */
		static const inline FName StyleSet = "StyleSet";

		/** For the navigation bar: the name of an FNavigationBarStyle in StyleSet, used instead of the default style. */
		static const inline FName Style = "Style";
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
	
	/** How navigating to a target affects the current scope. */
	enum class EScopeBehavior : uint8
	{
		/** Keep the current scope up to the anchor and add the target beside it. */
		Append,
		/** Start a new scope containing only the target. */
		Replace,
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
 * Optional per-context configuration, mirroring the TEDS.NavigationContext scope behavior console variables. Anything
 * set here wins over the console variables for this context; anything left unset falls back to them.
 *
 * Can be added to the navigation context row or to any scope the context row is parented to. The closest config with
 * an opinion is used, and a config that leaves the question unset is looked past:
 * - Scope behavior: the closest config setting either the matching internal/external behavior or the default. Within
 *   that config the internal/external behavior beats the default, so a closer default also beats a further specific
 *   behavior.
 * - Breadcrumb scope behavior: the closest config that sets it.
 */
USTRUCT()
struct FNavigationContextConfigColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	/** What the internal and external behaviors fall back to before the console variables. */
	TOptional<UE::Editor::DataStorage::NavigationContext::EScopeBehavior> DefaultScopeBehavior;

	/** How navigating to a target already in the current scope behaves. */
	TOptional<UE::Editor::DataStorage::NavigationContext::EScopeBehavior> InternalScopeBehavior;

	/** How navigating to a target outside the current scope behaves. */
	TOptional<UE::Editor::DataStorage::NavigationContext::EScopeBehavior> ExternalScopeBehavior;

	/** The behavior a breadcrumb requests when one of its parent path steps is clicked. */
	TOptional<UE::Editor::DataStorage::NavigationContext::EScopeBehavior> BreadcrumbScopeBehavior;
};

/**
 * Names the UToolMenus menu a navigation context's breadcrumbs open when right-clicked. Can be added to the navigation
 * context row or to any scope it's parented to; the closest one naming a menu wins. Without one, or when the named menu
 * isn't registered, the default menu is used.
 * @see UTedsNavigationBreadcrumbMenuContext in TedsNavigationContextMenus.h for the context the menu is generated with.
 */
USTRUCT()
struct FNavigationBreadcrumbMenuColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	FName MenuName;
};

/**
 * Holds a target purpose that dependent views can be created from.
 * Unlike the configuration columns, it is read only from the navigation context row itself and isn't inherited
 * through scopes: a context nested under another context's views would otherwise take on that context's purpose.
 */
USTRUCT()
struct FNavigationTargetPurposeColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	UE::Editor::DataStorage::IUiProvider::FPurposeID TargetPurpose;
};

/**
 * A tag that identifies the relationship rows between Navigation Contexts and Targets.
 */
USTRUCT()
struct FNavigationViewTag : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * Represents a navigational chain of several points together
 */
USTRUCT()
struct FNavigationViewScopeColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	/** Points to all target rows in scope */
	UPROPERTY()
	TArray<FTedsRowHandle> Targets;
	
	UPROPERTY()
	FTedsRowHandle CurrentTarget;
};

/**
 * Represents a sub-range within another scope
 */
USTRUCT()
struct FNavigationSubScopeItem
{
	GENERATED_BODY()

	/** The beginning index of the sub-scope */
	UPROPERTY()
	int32 Start = INDEX_NONE;

	/** The final index of the sub-scope */
	UPROPERTY()
	int32 End = INDEX_NONE;

	bool IsValid() const
	{
		return Start != INDEX_NONE && Start <= End;
	}

	/** Whether the sub-scope is a valid range within a scope with the given number of targets. */
	bool IsValidFor(int32 NumTargets) const
	{
		return Start >= 0 && Start <= End && End < NumTargets;
	}

	bool Contains(int32 Index) const
	{
		return IsValid() && Index >= Start && Index <= End;
	}

	/** Whether the two sub-scopes share at least one index. Sub-scopes that are only adjacent don't intersect. */
	bool Intersects(const FNavigationSubScopeItem& Other) const
	{
		return IsValid() && Other.IsValid() && Start <= Other.End && Other.Start <= End;
	}

	/** Grows the sub-scope just enough to contain the index. Does nothing for INDEX_NONE. */
	void Include(int32 Index)
	{
		if (Index == INDEX_NONE)
		{
			return;
		}

		if (IsValid())
		{
			Start = FMath::Min(Start, Index);
			End = FMath::Max(End, Index);
		}
		else
		{
			Start = Index;
			End = Index;
		}
	}

	bool operator==(const FNavigationSubScopeItem& Other) const
	{
		return Start == Other.Start && End == Other.End;
	}
};

/**
 * Represents the sub-ranges within another scope.
 * Once normalized, the items are sorted, within the scope's bounds, and never overlap. Adjacent items are allowed.
 */
USTRUCT()
struct FNavigationSubScopeColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FNavigationSubScopeItem> Items;

	/** The index in Items of the sub-scope containing the target index, or INDEX_NONE if there isn't one. */
	int32 FindItemContaining(int32 Index) const
	{
		return Items.IndexOfByPredicate([Index](const FNavigationSubScopeItem& Item) { return Item.Contains(Index); });
	}

	/** Drops invalid items, clamps the rest to a scope with the given number of targets, sorts, and merges overlaps. */
	void Normalize(int32 NumTargets)
	{
		Items.RemoveAll([](const FNavigationSubScopeItem& Item) { return !Item.IsValid(); });
		for (FNavigationSubScopeItem& Item : Items)
		{
			Item.Start = FMath::Max(Item.Start, 0);
			Item.End = FMath::Min(Item.End, NumTargets - 1);
		}
		Items.RemoveAll([](const FNavigationSubScopeItem& Item) { return !Item.IsValid(); });

		Items.Sort([](const FNavigationSubScopeItem& A, const FNavigationSubScopeItem& B)
		{
			return A.Start != B.Start ? A.Start < B.Start : A.End < B.End;
		});

		int32 WriteIndex = 0;
		for (int32 ReadIndex = 1; ReadIndex < Items.Num(); ++ReadIndex)
		{
			if (Items[ReadIndex].Start <= Items[WriteIndex].End)
			{
				Items[WriteIndex].End = FMath::Max(Items[WriteIndex].End, Items[ReadIndex].End);
			}
			else
			{
				Items[++WriteIndex] = Items[ReadIndex];
			}
		}
		if (!Items.IsEmpty())
		{
			Items.SetNum(WriteIndex + 1, EAllowShrinking::No);
		}
	}

	/**
	 * Re-expresses the sub-scopes against the targets of the next scope. Sub-scopes are tracked by the targets they start
	 * and end on, so inserting targets shifts or grows them naturally.
	 * @param OldTargets The targets the sub-scopes are currently indexing into.
	 * @param NewTargets The targets of the next scope.
	 * @param AnchorTarget The target the new targets were placed next to. Truncating the targets only removes those after it.
	 * @return The normalized sub-scopes. Those that were entirely truncated away are gone, and those that were partly
	 *         truncated end at the anchor.
	 */
	FNavigationSubScopeColumn Remapped(TConstArrayView<FTedsRowHandle> OldTargets, TConstArrayView<FTedsRowHandle> NewTargets, const FTedsRowHandle& AnchorTarget) const
	{
		FNavigationSubScopeColumn Result;
		for (const FNavigationSubScopeItem& Item : Items)
		{
			if (!Item.IsValidFor(OldTargets.Num()))
			{
				continue;
			}

			const int32 Start = NewTargets.IndexOfByKey(OldTargets[Item.Start]);
			if (Start == INDEX_NONE)
			{
				continue;
			}

			int32 End = NewTargets.IndexOfByKey(OldTargets[Item.End]);
			if (End == INDEX_NONE && AnchorTarget != FTedsRowHandle{})
			{
				// The end was truncated away, which only removes targets after the anchor.
				End = NewTargets.IndexOfByKey(AnchorTarget);
			}

			Result.Items.Add({ .Start = Start, .End = End });
		}
		Result.Normalize(NewTargets.Num());
		return Result;
	}

	bool operator==(const FNavigationSubScopeColumn& Other) const
	{
		return Items == Other.Items;
	}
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
