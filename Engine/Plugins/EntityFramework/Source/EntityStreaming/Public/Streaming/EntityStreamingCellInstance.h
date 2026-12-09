// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "EntityStreamingFwd.h"
#include "Streaming/EntityStreamingContext.h"
#include "Streaming/Entity/AssetUserDataEntity.h"

/**
 * Runtime instance of a streaming cell with state tracking.
 */
struct FStreamingCellInstance
{
	FStreamingCellInstance(const FEntityStreamingCell& InStreamingCell)
		: StreamingCell(InStreamingCell)
	{}

	const FEntityStreamingCell& StreamingCell;

	enum class EState : int32
	{
		Unloaded,
		Loading,
		Loaded,
		PendingInit,
		Initialize,
		Initialized,
		PendingUninit,
		Uninitialize
	};

	friend inline FString LexToString(FStreamingCellInstance::EState InState)
	{
		switch (InState)
		{
		case EState::Unloaded:
			return TEXT("Unloaded");
		case EState::Loading:
			return TEXT("Loading");
		case EState::Loaded:
			return TEXT("Loaded");
		case EState::PendingInit:
			return TEXT("PendingInit");
		case EState::Initialize:
			return TEXT("Initialize");
		case EState::Initialized:
			return TEXT("Initialized");
		case EState::PendingUninit:
			return TEXT("PendingUninit");
		case EState::Uninitialize:
			return TEXT("Uninitialize");
		}
		checkNoEntry();
		return TEXT("Invalid");
	}

	EState State = EState::Unloaded;

	/** True when this cell is counted in NumTransitioningCells. */
	bool bIsTransitioning = false;

	/** True when the cell package failed to load: the cell is not requested again. Set on the game thread, read by the streaming task. */
	std::atomic<bool> bLoadFailed = false;

	TUniquePtr<FEntityStreamingContext> StreamingContext;

	UEntityStreamingAssetUserData* AssetUserData = nullptr;

	FName PackageName;
	TArray<TNotNull<verse::entity*>> LoadedEntities;

	std::atomic<uint32> LoadFrame = 0;	// The last frame this cell instance was intersecting with a streaming context for loading.
	std::atomic<uint32> InitFrame = 0;	// The last frame this cell instance was intersecting with a streaming context for initialization.

	double MinSortingPriority = MAX_dbl;

	/**
	 * The filters of the cell, group after group, as indices in the filter states of the world, and for each group the
	 * index in FilterIndices one past its last filter. Set when the container starts streaming.
	 */
	TArray<int32> FilterIndices;
	TArray<int32> FilterGroupEnds;

	/**
	 * The state of the cell's filter groups, as an EEntityStreamingFilterState (Included for a cell without
	 * filters). Evaluated by the container when a filter state changes, read by the streaming update task.
	 */
	std::atomic<uint8> FilterState = 2;
};