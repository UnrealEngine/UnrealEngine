// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "MountInspectorTypes.h"
#include "Templates/Tuple.h"
#include "UObject/NameTypes.h"
#include "ViewModel/MountInspectorListViewModel.h"

enum class EMountInspectorBundleRowKind : uint8
{
	Bundle = 0,
	/** The containers with files that no bundle owns. Always after the bundles. */
	UnbundledGroup,
	/** A container listed under the Bundle or UnbundledGroup row above it. */
	Container,
};

/** One visible line. The tree is flattened, so the renderer draws a plain list and indents Container rows. */
struct FMountInspectorBundleRow
{
	EMountInspectorBundleRowKind Kind = EMountInspectorBundleRowKind::Bundle;
	/** Index into FMountInspectorSnapshot::Bundles. For a Container row, the bundle it is listed under. INDEX_NONE for the UnbundledGroup row and the containers under it. */
	int32 BundleIndex = INDEX_NONE;
	/** Container rows only. Index into FMountInspectorSnapshot::Containers. */
	int32 ContainerIndex = INDEX_NONE;
	/** Container rows only. One bit per EMountInspectorFileType that the bundle owns, or under the UnbundledGroup row, that no bundle owns. */
	uint8 FileTypeMask = 0;
	/** Container rows only. Follows the FullPaths option. */
	FString Directory;
	/** Bundle and UnbundledGroup rows only. */
	bool bExpanded = false;
	/** Bundle and UnbundledGroup rows shown only because a container name matches the filter. They stay expanded and can't be collapsed. */
	bool bExpansionForced = false;

	bool IsFileFromBundle(EMountInspectorFileType FileType) const
	{
		return (FileTypeMask & (1 << static_cast<uint8>(FileType))) != 0;
	}
};

/**
 * Counts for the header line. NumShown counts the bundle rows that pass the filters. The other counts cover the whole snapshot.
 * The unbundled counts stay 0 while files are still being matched to bundles.
 */
struct FMountInspectorBundlesSummary
{
	int32 NumBundles = 0;
	int32 NumShown = 0;
	int32 NumMounted = 0;
	/** Containers with at least one file that no bundle owns. */
	int32 NumUnbundledContainers = 0;
	/** Of those, the ones where a file that no bundle owns is mounted. Content mounted outside the bundle manager is usually what the group is there to show. */
	int32 NumUnbundledMounted = 0;
};

/**
 * The Install Bundles tab: each bundle, expandable to the containers it owns files in, then a group of the containers with files
 * that no bundle owns. The name filter matches a bundle name, or a container name, which holds the bundle open. The state filter
 * applies to the containers. The selection is kept across rebuilds by bundle name or group, and container name and directory.
 */
class FMountInspectorBundlesViewModel final : public FMountInspectorListViewModel
{
public:
	using FMountInspectorListViewModel::FMountInspectorListViewModel;

	/** Handles the list actions, plus Expand, Collapse and Activate. Returns true if the action did something. */
	bool HandleAction(EMountInspectorAction Action);

	/**
	 * RowIndex is an index into GetRows(). Returns false and does nothing unless it is a Bundle or UnbundledGroup row that isn't
	 * held open by the filter.
	 */
	bool ToggleExpanded(int32 RowIndex);

	void SetAllExpanded(bool bExpanded);

	/**
	 * Whether bundles that own no files are listed, such as bundles delivered by sources without FileRegex patterns. Off by
	 * default. While files are still being matched to bundles, every bundle has no files yet.
	 */
	void SetShowEmptyBundles(bool bShow);
	bool GetShowEmptyBundles() const;

	TConstArrayView<FMountInspectorBundleRow> GetRows() const;
	const FMountInspectorBundlesSummary& GetSummary() const;

	/** A short description of what the bundle owns, such as "2 containers - pak utoc". BundleIndex is into FMountInspectorSnapshot::Bundles. */
	const FString& GetBundleSummary(int32 BundleIndex) const;

	/** The number of containers the bundle owns files in that have an EMountInspectorBundleWarnings. BundleIndex is into FMountInspectorSnapshot::Bundles. */
	int32 GetNumContainersWithWarnings(int32 BundleIndex) const;

	/** A short description of the UnbundledGroup row, such as "12 containers - 9 mounted". */
	const FString& GetUnbundledGroupSummary() const;

	/** The bundle of the selected Bundle row. Null for any other row. */
	const FMountInspectorBundle* GetSelectedBundle() const;

	/** Index into FMountInspectorSnapshot::Bundles of the selected Bundle row. INDEX_NONE for any other row. */
	int32 GetSelectedBundleIndex() const;

	/** The container of the selected Container row. Null for any other row. */
	const FMountInspectorContainer* GetSelectedContainer() const;

	/** True if the selected row is the UnbundledGroup row itself, not a container under it. */
	bool IsUnbundledGroupSelected() const;

private:
	virtual void RebuildRows() override;
	virtual int32 GetNumRows() const override;
	virtual void UpdateSelectionKey() override;

	void RebuildBundleSummaries();
	void AddUnbundledGroupRows();

	/**
	 * Adds a Bundle or UnbundledGroup row, then its containers if it is expanded. Containers holds a container index and a
	 * FileTypeMask per container. bNameMatches is false when the row is only shown because a container name matches the filter.
	 */
	void AddHeaderRows(EMountInspectorBundleRowKind Kind, int32 BundleIndex, bool bNameMatches, bool bUserExpanded, TConstArrayView<TPair<int32, uint8>> Containers);

	/** True if the selection key is this Bundle or UnbundledGroup row, or a container under it. */
	bool IsSelectionUnder(EMountInspectorBundleRowKind Kind, int32 BundleIndex) const;
	void SetUserExpanded(EMountInspectorBundleRowKind Kind, int32 BundleIndex, bool bExpanded);
	bool SetSelectedExpanded(bool bExpanded);

	TArray<FMountInspectorBundleRow> Rows;
	/** Parallel to FMountInspectorSnapshot::Bundles. */
	TArray<FString> BundleSummaries;
	/** Parallel to FMountInspectorSnapshot::Bundles. */
	TArray<int32> NumContainersWithWarnings;
	FString UnbundledGroupSummary;
	FMountInspectorBundlesSummary Summary;
	TSet<FName> ExpandedBundles;
	bool bUnbundledGroupExpanded = false;
	bool bShowEmptyBundles = false;

	/** The selection key. Nothing is selected when SelectedBundle is NAME_None and bSelectionInUnbundledGroup is false. */
	FName SelectedBundle;
	bool bSelectionInUnbundledGroup = false;
	/** Empty when the selected row is a Bundle or UnbundledGroup row. */
	FString SelectedName;
	FString SelectedDirectory;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
