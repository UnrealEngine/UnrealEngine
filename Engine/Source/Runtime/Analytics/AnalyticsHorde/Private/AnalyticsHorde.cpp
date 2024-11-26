// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnalyticsHorde.h"
#include "AnalyticsET.h"
#include "IAnalyticsProviderET.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

IMPLEMENT_MODULE( FAnalyticsHorde, AnalyticsHorde );

void FAnalyticsHorde::StartupModule()
{
}

void FAnalyticsHorde::ShutdownModule()
{
}

FString GetServerURL()
{
	static FString ServerURL;

	if (ServerURL.IsEmpty())
	{
		if (false == FParse::Value(FCommandLine::Get(), TEXT("HordeServerUrl="), ServerURL))
		{
			ServerURL = FPlatformMisc::GetEnvironmentVariable(TEXT("UE_HORDE_URL"));
		}
	}
	return ServerURL;
}

TSharedPtr<IAnalyticsProvider> FAnalyticsHorde::CreateAnalyticsProvider(const FAnalyticsProviderConfigurationDelegate& GetConfigValue) const
{
	if (GetConfigValue.IsBound())
	{
		TSharedPtr<IAnalyticsProviderET> AnalyicsProviderET = FAnalyticsET::Get().CreateAnalyticsProviderET(GetConfigValue);

		if (AnalyicsProviderET.IsValid())
		{
			// Check if we have specified a Horde URL in the environment. This allows jobs running on Horde to send telemetry directly to the server they were run on
			const FString HordeServerURL = GetServerURL();

			if (!HordeServerURL.IsEmpty())
			{
				TArray<FString> AltDomains;
				AnalyicsProviderET->SetURLEndpoint(HordeServerURL, AltDomains);
			}
		}
		
		return AnalyicsProviderET;
	}

	return nullptr;
}
