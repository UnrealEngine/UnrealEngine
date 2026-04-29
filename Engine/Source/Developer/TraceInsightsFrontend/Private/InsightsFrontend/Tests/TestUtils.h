// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#include "Containers/UnrealString.h"
#include "ProfilingDebugging/TraceAuxiliary.h" // for FTraceAuxiliary::EConnectionType
#include "Trace/StoreClient.h"

class FAutomationTestBase;

namespace UE::Insights::Automation::TestNames
{
	const FStringView HubTests = TEXTVIEW("UnrealInsights.Hub.");
	const FStringView FrontendUnitTests = TEXTVIEW("UnrealInsights.Frontend.UnitTest.");

	inline const FString& GetHubTestBaseName()
	{
		static const FString HubTestName = HubTests.GetData() + FString(TEXT("UnrealTraceServer."));
		return HubTestName;
	}

	inline const FString& GetFrontendUnitTestBaseName()
	{
		static const FString UnitTestBaseName = FrontendUnitTests.GetData();
		return UnitTestBaseName;
	}

} //namespace UE::Insights::Automation::TestNames


class FTestUtils
{
public:
	FTestUtils(FAutomationTestBase* Test);

	bool FileContainsString(const FString& PathToFile, const FString& ExpectedString, double Timeout) const;
	bool KillUTS(double Timeout = 30.0) const;
	FString GetUTSPath() const;
	bool SetupUTS(double Timeout = 30.0, bool bUseFork = false) const;
	bool IsUnrealTraceServerReady(const TCHAR* Host = TEXT("localhost"), int32 Port = 0U) const;
	void ResetSession() const;
	bool StartTracing(FTraceAuxiliary::EConnectionType ConnectionType, double Timeout = 10.0) const;
	bool IsTraceHasLiveStatus(const FString& TraceName, const TCHAR* Host = TEXT("localhost"), int32 Port = 0U) const;


private:
	FAutomationTestBase* Test;
	TSharedPtr<UE::Trace::FStoreClient> CreateStoreClient(const TCHAR* Host, int32 Port) const;
	uint32 GetValidSessionCount(TSharedPtr<UE::Trace::FStoreClient> StoreClient) const;
	const UE::Trace::FStoreClient::FTraceInfo* FindTraceInfoByName(TSharedPtr<UE::Trace::FStoreClient> StoreClient, const FString& TraceName) const;

};


