// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Interfaces/IAnalyticsProvider.h"
#include "Interfaces/IAnalyticsTracer.h"
#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

DECLARE_LOG_CATEGORY_EXTERN(LogRuntimeTelemetry, Log, All);

/**
 * 
 */
class RUNTIMETELEMETRY_API FRuntimeTelemetry
{
public:
	FRuntimeTelemetry() = default;
	~FRuntimeTelemetry() = default;

	static FRuntimeTelemetry& Get();

	void StartSession();
	void EndSession();

	/** Useful event recording functions */
	void RecordEvent_IoStoreOnDemand(const FString& Context, TArray<FAnalyticsEventAttribute> Attributes = {});
	void RecordEvent_MemoryLLM(const FString& Context, TArray<FAnalyticsEventAttribute> Attributes = {});
	
private:	

};



