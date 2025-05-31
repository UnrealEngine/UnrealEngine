// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/UnrealString.h"
#include "ProfilingDebugging/TraceAuxiliary.h" // for FTraceAuxiliary::EConnectionType

#define UE_API TRACEINSIGHTS_API

class FAutomationTestBase;

class FInsightsTestUtils
{
public:
	UE_API FInsightsTestUtils(FAutomationTestBase* Test);

	UE_API bool AnalyzeTrace(const TCHAR* Path) const;
	UE_API bool FileContainsString(const FString& PathToFile, const FString& ExpectedString, double Timeout) const;
	UE_API bool SetupUTS(double Timeout = 30.0, bool bUseFork = false) const;
	UE_API bool KillUTS(double Timeout = 30.0) const;
	UE_API bool StartTracing(FTraceAuxiliary::EConnectionType ConnectionType, double Timeout = 10.0) const;
	UE_API bool IsUnrealTraceServerReady(const TCHAR* Host = TEXT("localhost"), int32 Port = 0U) const;
	UE_API bool IsTraceHasLiveStatus(const FString& TraceName, const TCHAR* Host = TEXT("localhost"), int32 Port = 0U) const;
	UE_API void ResetSession() const;
	UE_API FString GetLiveTrace(const TCHAR* Host = TEXT("localhost"), int32 Port = 0U) const;
	UE_API FString GetUTSPath() const;

private:
	FAutomationTestBase* Test;
};

#undef UE_API
