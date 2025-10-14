// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "AsyncDetailViewDiff.h"
#include "UObject/Object.h"
#include "Templates/SharedPointer.h"

class SLinkableScrollBar;

class FInstanceDataObjectFixupPanel : public TSharedFromThis<FInstanceDataObjectFixupPanel>
{
public:
	enum class EViewFlags : uint8
	{
		None = 0,
		HideLooseProperties = (1 << 0), // hide properties with isLoose metadata set to true
		IncludeOnlySetBySerialization = (1 << 1), // hide properties that weren't set by serialization
		AllowRemapLooseProperties = (1 << 3),
		ReadonlyValues = (1 << 2),

		// displays only properties found in the property bag, allow remapping, and disallow value edits
		DefaultLeftPanel = IncludeOnlySetBySerialization | AllowRemapLooseProperties | ReadonlyValues,
		// display only properties found in latest version of the class but allow value edits
		DefaultRightPanel = HideLooseProperties,
	};
	
	FInstanceDataObjectFixupPanel(
		TConstArrayView<TObjectPtr<UObject>> InstanceDataObjects, TObjectPtr<UObject> InstanceDataObjectsOwner, EViewFlags ViewFlags);
	~FInstanceDataObjectFixupPanel();
	
	int32 Find(UObject* Value) const;
	TSharedPtr<IDetailsView>& GenerateDetailsView(bool bScrollbarOnLeft = false);
	
	void SetDiffAgainstLeft(const TSharedPtr<FAsyncDetailViewDiff>& DiffAgainstLeft);
	void SetDiffAgainstRight(const TSharedPtr<FAsyncDetailViewDiff>& DiffAgainstRight);
	TSharedPtr<FAsyncDetailViewDiff> GetDiffAgainstLeft() const;
	TSharedPtr<FAsyncDetailViewDiff> GetDiffAgainstRight() const;

	bool ShouldSplitterIgnoreRow(const TWeakPtr<FDetailTreeNode>& DetailTreeNode) const;
	bool AreAllConflictsRedirected() const;
	const FPropertyPath& GetOriginalPath(const FPropertyPath& Path) const;
	
	void MarkForDelete(const FPropertyPath& Path);
	// pass-by-copy version for delegates. Use MarkForDelete when possible
	void OnMarkForDelete(FPropertyPath Path);
	// mark all conflicted properties for delete (FixupMode only)
	void AutoApplyMarkDeletedActions();

	// returns true if the provided path is an unknown property that needs to be redirected via IDT
	bool PropertyNeedsRedirect(const FPropertyPath& Path) const;

	bool HasViewFlag(EViewFlags Flag);

	// Initialized by SInstanceDataObjectFixupTool
	TSharedPtr<IDetailsView> DetailsView;
	TSharedPtr<SLinkableScrollBar> LinkableScrollBar;

private:
	friend class FInstanceDataObjectFixupSpecification; // for access to Redirects
	friend class FInstanceDataObjectNameWidgetOverride;
	friend class UInstanceDataObjectFixupUndoHandler;
	struct FRevertInfo
	{
		TArray<uint8> OriginalValue;
		FPropertyPath OriginalPath;
		bool bHadSkipSerialization;
		bool bWasHidden;
	};

	void RedirectProperty(const FPropertyPath& From, const FPropertyPath& To);
	// pass-by-copy version for delegates. Use RedirectProperty when possible
	void OnRedirectProperty(FPropertyPath From, FPropertyPath To);
	
	TArray<TObjectPtr<UObject>> Instances; // stores either InstanceDataObject property bag or just regular objects
	TObjectPtr<UObject> InstancesOwner; // if not null, then it stores the common parent for the instances.

	TMap<FPropertyPath, FRevertInfo> RevertInfo;
	TSet<FPropertyPath> MarkedForDelete;
	
	TWeakPtr<FAsyncDetailViewDiff> DiffAgainstLeft;
	TWeakPtr<FAsyncDetailViewDiff> DiffAgainstRight;
	EViewFlags ViewFlags = EViewFlags::None;
};
