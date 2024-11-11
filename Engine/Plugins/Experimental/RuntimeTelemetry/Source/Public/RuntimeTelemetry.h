// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IAnalyticsProvider.h"
#include "Interfaces/IAnalyticsTracer.h"
#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

/**
 * 
 */
class RUNTIMETELEMETRY_API FRuntimeTelemetry
{
public:
	FRuntimeTelemetry() {};
	~FRuntimeTelemetry() {};

	static FRuntimeTelemetry& Get();

	void StartSession();
	void EndSession();

private:	

	void RecordEvent_IoStoreOnDemand(const FString& Context);
	void RecordEvent_LLMSystemMemory(const FString& Context);
	void RecordEvent_LLMAssetClassMemory(const FString& Context);
	void RecordEvent_LLMAssetMemory(const FString& Context);
};



