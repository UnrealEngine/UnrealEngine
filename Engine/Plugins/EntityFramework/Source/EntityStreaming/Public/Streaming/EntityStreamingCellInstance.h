// Copyright Epic Games, Inc. All Rights Reserved.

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
};