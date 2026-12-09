// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NNERuntime.h"

#include "NNERuntimeCPU.h"
#include "Templates/Function.h"
#include "MHTechTrackerTestRuntime.generated.h"

// An NNE provider confined to the test fixtures; the tracker asset uses its normal backend selection API.
UCLASS(Transient)
class UMHTechTrackerTestRuntime : public UObject, public INNERuntime, public INNERuntimeCPU
{
	GENERATED_BODY()

public:
	TFunction<TSharedPtr<UE::NNE::IModelCPU>()> ModelFactory;

	virtual FString GetRuntimeName() const override
	{
		return GetName();
	}

	virtual ECanCreateModelCPUStatus CanCreateModelCPU(const TObjectPtr<UNNEModelData>) const override
	{
		return ECanCreateModelCPUStatus::Ok;
	}

	virtual TSharedPtr<UE::NNE::IModelCPU> CreateModelCPU(const TObjectPtr<UNNEModelData>) override
	{
		return ModelFactory ? ModelFactory() : nullptr;
	}

	virtual ECanCreateModelDataStatus CanCreateModelData(
		const FString&, TConstArrayView64<uint8>, const TMap<FString, TConstArrayView64<uint8>>&, const FGuid&, const ITargetPlatform*) const override
	{
		return ECanCreateModelDataStatus::Fail;
	}

	virtual TSharedPtr<UE::NNE::FSharedModelData> CreateModelData(
		const FString&, TConstArrayView64<uint8>, const TMap<FString, TConstArrayView64<uint8>>&, const FGuid&, const ITargetPlatform*) override
	{
		return nullptr;
	}

	virtual FString GetModelDataIdentifier(
		const FString&, TConstArrayView64<uint8>, const TMap<FString, TConstArrayView64<uint8>>&, const FGuid&, const ITargetPlatform*) const override
	{
		return {};
	}
};
