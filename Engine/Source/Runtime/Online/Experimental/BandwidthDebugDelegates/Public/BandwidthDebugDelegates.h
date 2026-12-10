// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once
#include "CoreMinimal.h"	
#include "UObject/Interface.h"
#include "Containers/StringView.h"

#include "BandwidthDebugDelegates.generated.h"

#define UE_API BANDWIDTHDEBUGDELEGATES_API

namespace UE::ClientBandwidthDelegates
{
	/** One tracked service's allocation state, as the downlink bandwidth manager sees it. */
	struct FDebugServiceAllocation
	{
		int32 ServiceID = 0;
		FString ServiceName;
		bool bActiveConnection = false;
		int32 AllotedBandwidthKbps = 0;
		int32 BandwidthUtilizedByServiceKbps = 0;
		/** After preset overrides. 0 means no guaranteed minimum. */
		int32 GuaranteedBandwidthInKbps = 0;
		/** After preset overrides. 0 means unlimited. */
		int32 BandwidthThrottleLimitInKbps = 0;
	};

	/** The active services in one priority bucket, in distribution order. */
	struct FDebugPriorityBucketAllocation
	{
		FString PriorityName;
		TArray<FDebugServiceAllocation> Services;
	};

	/** Everything the downlink bandwidth manager distributed in its most recent pass. */
	struct FDebugBandwidthAllocationSnapshot
	{
		/** The amount distributed to services, after the gameplay reserve and protection padding. */
		int32 BandwidthBudgetKbps = 0;
		/** The most recent result from the bandwidth measurement tool. 0 means no measurement has completed. */
		int32 MeasuredBandwidthKbps = 0;
		float PriorityWeightFactor = 0.0f;
		/** Highest priority first. */
		TArray<FDebugPriorityBucketAllocation> PriorityBuckets;
		TArray<FDebugServiceAllocation> InactiveServices;
	};

	DECLARE_MULTICAST_DELEGATE_FiveParams(FOnAdditionToDebugTextDisplay, FStringView, FStringView, float, FColor, bool);

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnAdditionToDebugAllocationDisplay, FStringView, const FDebugBandwidthAllocationSnapshot&);

	DECLARE_MULTICAST_DELEGATE_OneParam(FOnClearForTick, FStringView);
}

UINTERFACE(MinimalAPI)
class UClientBandwidthGlobalDelegates : public UInterface
{
	GENERATED_BODY()
};

class IClientBandwidthGlobalDelegates
{
	GENERATED_BODY()

public:
	UE_API static void AddTextToDebugDisplay(FStringView CategoryName, FStringView TextToPrint, float Scale, FColor Color, bool bIsSubHeader = false);

	UE_API static FDelegateHandle BindToTextAdditionForDebugDisplay(TFunction<void(FStringView, FStringView, float, FColor, bool)> Callback);

	UE_API static void ClearDebugInfoForTick(FStringView CategoryName);

	UE_API static FDelegateHandle BindToClearDebugInfoForTick(TFunction<void(FStringView)> Callback);

	UE_API static void UnbindAllToClearDebugInfoForTick(FDelegateHandle Handle);

	UE_API static void UnbindAllToTextAdditionForDebugDisplay(FDelegateHandle Handle);

	UE_API static void AddBandwidthAllocationToDebugDisplay(FStringView CategoryName, const UE::ClientBandwidthDelegates::FDebugBandwidthAllocationSnapshot& Snapshot);

	UE_API static FDelegateHandle BindToBandwidthAllocationAdditionForDebugDisplay(TFunction<void(FStringView, const UE::ClientBandwidthDelegates::FDebugBandwidthAllocationSnapshot&)> Callback);

	UE_API static void UnbindAllToBandwidthAllocationAdditionForDebugDisplay(FDelegateHandle Handle);
};
#undef UE_API