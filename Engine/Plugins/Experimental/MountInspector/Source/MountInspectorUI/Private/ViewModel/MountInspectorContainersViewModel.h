// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MountInspectorDefines.h"

#if UE_WITH_IODISPATCHER_DEBUG_INFO

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "ViewModel/MountInspectorListViewModel.h"

struct FMountInspectorContainer;

struct FMountInspectorContainerRow
{
	/** Index into FMountInspectorSnapshot::Containers. */
	int32 ContainerIndex = INDEX_NONE;
	/** Follows the FullPaths option. */
	FString Directory;
};

/** Counts for the header line. NumShown counts the rows that pass the filters. The other counts cover the whole snapshot. */
struct FMountInspectorContainersSummary
{
	int32 NumContainers = 0;
	int32 NumShown = 0;
	int32 NumMounted = 0;
	int32 NumProblems = 0;
	int32 NumBundleWarnings = 0;
};

/** The Containers tab: a flat list of every container. The selection is kept across rebuilds by container name and directory. */
class FMountInspectorContainersViewModel final : public FMountInspectorListViewModel
{
public:
	using FMountInspectorListViewModel::FMountInspectorListViewModel;

	/** Returns true if the action did something. */
	bool HandleAction(EMountInspectorAction Action);

	/** Clears the name filter and sets the state filter. */
	void ShowStateFilter(EMountInspectorStateFilter Filter);

	/** Selects the container and scrolls to it. Clears the filters if they hide it. */
	void ShowContainer(const FString& Name, const FString& Directory);

	TConstArrayView<FMountInspectorContainerRow> GetRows() const;
	const FMountInspectorContainersSummary& GetSummary() const;
	const FMountInspectorContainer* GetSelectedContainer() const;

private:
	virtual void RebuildRows() override;
	virtual int32 GetNumRows() const override;
	virtual void UpdateSelectionKey() override;

	bool PassesFilters(const FMountInspectorContainer& Container) const;

	TArray<FMountInspectorContainerRow> Rows;
	FMountInspectorContainersSummary Summary;
	FString SelectedName;
	FString SelectedDirectory;
};

#endif // UE_WITH_IODISPATCHER_DEBUG_INFO
