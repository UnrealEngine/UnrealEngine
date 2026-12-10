// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Box2D.h"
#include "Templates/RefCounting.h"

#include <atomic>

#include "MaterialCacheResidency.generated.h"

UENUM()
enum class EMaterialCacheResidencyMode : uint8
{
	Query,
	Request,
	RequestAndPin UMETA(DisplayName = "Request And Pin"),
};

enum class EMaterialCacheResidencyStatus : uint8
{
	Pending,
	Completed,
	Resident,
	TimedOut,
	Released,
	Invalidated,
	RejectedNoAllocation,
	RejectedInvalidRegion,
	RejectedLevelOutOfRange,
	RejectedRegionTooLarge,
	RejectedPinBudget,
};

struct FMaterialCacheResidencyParams
{
	/** Request mode */
	EMaterialCacheResidencyMode Mode = EMaterialCacheResidencyMode::Query;

	/** Region in the textures UV space */
	FBox2f UVRegion = FBox2f(FVector2f::Zero(), FVector2f::One());

	/** Level requested */
	int32 MipLevel = 0;

	/** General timeout in seconds */
	float AcquireTimeoutSeconds = 5.0f;
};

struct FMaterialCacheResidencyResult
{
	bool IsFullyResident() const
	{
		return TileCount > 0 && ResidentTileCount == TileCount;
	}

	/** Tiles the region covers at the requested level, zero if failed */
	int32 TileCount = 0;

	/** How many of those tiles are resident */
	int32 ResidentTileCount = 0;

	/** Finest level at or coarser than the requested one that is fully resident across the region, INDEX_NONE if none */
	int32 FinestResidentLevel = INDEX_NONE;
};

class FMaterialCacheResidencyTask final : public FRefCountedObject
{
public:
	explicit FMaterialCacheResidencyTask(const FMaterialCacheResidencyParams& InParams)
		: Params(InParams)
	{
		
	}

	const FMaterialCacheResidencyParams& GetParams() const
	{
		return Params;
	}
	
	EMaterialCacheResidencyMode GetMode() const
	{
		return Params.Mode;
	}
	
	bool IsPin() const
	{
		return Params.Mode == EMaterialCacheResidencyMode::RequestAndPin;
	}
	
	bool IsQuery() const
	{
		return Params.Mode == EMaterialCacheResidencyMode::Query;
	}
	
public:
	EMaterialCacheResidencyStatus GetStatus() const
	{
		return static_cast<EMaterialCacheResidencyStatus>(PackedStatus.load(std::memory_order_acquire));
	}

	const FMaterialCacheResidencyResult& GetResult() const
	{
		return Result;
	}

	void SetStatus(EMaterialCacheResidencyStatus In)
	{
		PackedStatus.store(static_cast<uint8>(In), std::memory_order_release);
	}

	void SetResult(const FMaterialCacheResidencyResult& In)
	{
		Result = In;
	}

	void Cancel()
	{
		bCancelRequested.store(true, std::memory_order_release);
	}

	bool IsCancelled() const
	{
		return bCancelRequested.load(std::memory_order_acquire);
	}

private:
	FMaterialCacheResidencyResult Result;
	FMaterialCacheResidencyParams Params;

	std::atomic<uint8> PackedStatus { static_cast<uint8>(EMaterialCacheResidencyStatus::Pending) };
	std::atomic<bool>  bCancelRequested { false };
};

class FMaterialCacheResidencyHandle
{
public:
	FMaterialCacheResidencyHandle() = default;
	
	FMaterialCacheResidencyHandle(const FMaterialCacheResidencyHandle&) = delete;
	FMaterialCacheResidencyHandle& operator=(const FMaterialCacheResidencyHandle&) = delete;;

	explicit FMaterialCacheResidencyHandle(FMaterialCacheResidencyTask* InTask) : Task(InTask)
	{
		
	}

	~FMaterialCacheResidencyHandle()
	{
		Release();
	}


	FMaterialCacheResidencyHandle(FMaterialCacheResidencyHandle&& Other) : Task(MoveTemp(Other.Task))
	{
		
	}

	FMaterialCacheResidencyHandle& operator=(FMaterialCacheResidencyHandle&& Other)
	{
		if (this != &Other)
		{
			Release();
			Task = MoveTemp(Other.Task);
		}
		return *this;
	}

	bool IsValid() const
	{
		return Task.IsValid();
	}

	EMaterialCacheResidencyStatus GetStatus() const
	{
		return Task ? Task->GetStatus() : EMaterialCacheResidencyStatus::Released;
	}

	bool IsComplete() const
	{
		return GetStatus() != EMaterialCacheResidencyStatus::Pending;
	}

	bool IsResident() const
	{
		return GetStatus() == EMaterialCacheResidencyStatus::Resident;
	}

	FMaterialCacheResidencyResult GetResult() const
	{
		return Task ? Task->GetResult() : FMaterialCacheResidencyResult();
	}

	void Release()
	{
		if (Task)
		{
			Task->Cancel();
			Task.SafeRelease();
		}
	}

private:
	TRefCountPtr<FMaterialCacheResidencyTask> Task;
};
