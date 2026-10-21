// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "MountInspectorTypes.h"
#include "UObject/NameTypes.h"
#include "ViewModel/MountInspectorListViewModel.h"

enum class EMountInspectorBundleRowKind : uint8
{
	Bundle = 0,
	/** A container listed under the bundle above it. */
	Container,
};

/** One visible line. The tree is flattened, so the renderer draws a plain list and indents Container rows. */
struct FMountInspectorBundleRow
{
	EMountInspectorBundleRowKind Kind = EMountInspectorBundleRowKind::Bundle;
	/** Index into FMountInspectorSnapshot::Bundles. For a Container row, the bundle it is listed under. */
	int32 BundleIndex = INDEX_NONE;
	/** Container rows only. Index into FMountInspectorSnapshot::Containers. */
	int32 ContainerIndex = INDEX_NONE;
	/** Container rows only. One bit per EMountInspectorFileType that the bundle owns. */
	uint8 FileTypeMask = 0;
	/** Container rows only. Follows the FullPaths option. */
	FString Directory;
	/** Bundle rows only. */
	bool bExpanded = false;
	/** Bundle rows shown only because a container name matches the filter. They stay expanded and can't be collapsed. */
	bool bExpansionForced = false;

	bool IsFileFromBundle(EMountInspectorFileType FileType) const
	{
		return (FileTypeMask & (1 << static_cast<uint8>(FileType))) != 0;
	}
};

/** Counts for the header line. NumShown counts the bundle rows that pass the filters. The other counts cover the whole snapshot. */
struct FMountInspectorBundlesSummary
{
	int32 NumBundles = 0;
	int32 NumShown = 0;
	int32 NumMounted = 0;
};

/**
 * The Install Bundles tab: each bundle, expandable to the containers it owns files in. The name filter matches a bundle name, or
 * a container name, which holds the bundle open. The state filter applies to the containers. The selection is kept across
 * rebuilds by bundle name, and container name and directory.
 */
class FMountInspectorBundlesViewModel final : public FMountInspectorListViewModel
{
public:
	using FMountInspectorListViewModel::FMountInspectorListViewModel;

	/** Handles the list actions, plus Expand, Collapse and Activate. Returns true if the action did something. */
	bool HandleAction(EMountInspectorAction Action);

	/** RowIndex is an index into GetRows(). Returns false and does nothing unless it is a Bundle row that isn't held open by the filter. */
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

	/** The bundle of the selected Bundle row. Null for a Container row. */
	const FMountInspectorBundle* GetSelectedBundle() const;

	/** The container of the selected Container row. Null for a Bundle row. */
	const FMountInspectorContainer* GetSelectedContainer() const;

private:
	virtual void RebuildRows() override;
	virtual int32 GetNumRows() const override;
	virtual void UpdateSelectionKey() override;

	void RebuildBundleSummaries();
	bool SetSelectedExpanded(bool bExpanded);

	TArray<FMountInspectorBundleRow> Rows;
	/** Parallel to FMountInspectorSnapshot::Bundles. */
	TArray<FString> BundleSummaries;
	FMountInspectorBundlesSummary Summary;
	TSet<FName> ExpandedBundles;
	bool bShowEmptyBundles = false;

	FName SelectedBundle;
	/** Empty when the selected row is a Bundle row. */
	FString SelectedName;
	FString SelectedDirectory;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
