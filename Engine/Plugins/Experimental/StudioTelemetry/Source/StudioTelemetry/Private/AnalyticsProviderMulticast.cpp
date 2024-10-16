// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnalyticsProviderMulticast.h"
#include "StudioTelemetryLog.h"
#include "Analytics.h"
#include "Interfaces/IAnalyticsProviderModule.h"
#include "AnalyticsProviderConfigurationDelegate.h"
#include "Misc/ConfigCacheIni.h"
#include "HttpModule.h"
#include "HttpManager.h"

static FString ProviderSection;

FString GetAnalyticsProviderConfiguration(const FString& Name, bool)
{
	FString Result;
	GConfig->GetString(*ProviderSection, *Name, Result, GEngineIni);
	return Result;
}

TSharedPtr<FAnalyticsProviderMulticast> FAnalyticsProviderMulticast::CreateAnalyticsProvider()
{
	return MakeShared<FAnalyticsProviderMulticast>();
}

TWeakPtr<IAnalyticsProvider> FAnalyticsProviderMulticast::GetAnalyticsProvider(const FString& Name)
{
	TSharedPtr<IAnalyticsProvider>* ProviderPtr = Providers.Find(Name);
	return ProviderPtr != nullptr ? *ProviderPtr : TSharedPtr<IAnalyticsProvider>();
}

FAnalyticsProviderMulticast::FAnalyticsProviderMulticast()
{
	const FString TelemetryProviderSection(TEXT("StudioTelemetry.Provider"));

	TArray<FString> SectionNames;
	
	if (GConfig->GetSectionNames(GEngineIni, SectionNames))
	{
		for (const FString& SectionName : SectionNames)
		{
			if (SectionName.Find(TelemetryProviderSection) != INDEX_NONE)
			{
				ProviderSection = SectionName;

				FString UsageType;

				// Validate the usage type is for this build type
				if (GConfig->GetString(*ProviderSection, TEXT("UsageType"), UsageType, GEngineIni))
				{
					bool IsValidUseCase = false;

#if WITH_EDITOR
					// Must specify a Editor usage type for this type build
					if (UsageType.Find(TEXT("Editor")) != INDEX_NONE)
					{
						IsValidUseCase |= true;
					}
#else 
					// Must specify a Runtime usage type for all non Editor builds
					if (UsageType.Find(TEXT("Runtime")) != INDEX_NONE)
					{
						IsValidUseCase |= true;
					}
#endif

#if WITH_SERVER_CODE
					// Must specify a Server usage type for this type build
					if (UsageType.Find(TEXT("Server")) != INDEX_NONE)
					{
						IsValidUseCase |= true;
					}
#endif

#if WITH_CLIENT_CODE
					// Must specify a Client usage type for this type build
					if (UsageType.Find(TEXT("Client")) != INDEX_NONE)
					{
						IsValidUseCase |= true;
					}
#endif

					if (IsValidUseCase == false)
					{
						// This provider is not valid for this use case
						continue;
					}
				}
				else
				{
					// Must always specify a usage type
					UE_LOG(LogStudioTelemetry, Warning, TEXT("There must be a valid UsageType specified for analytics provider %s"), *ProviderSection);
					continue;
				}

				FString ProviderModuleName;

				if (GConfig->GetString(*ProviderSection, TEXT("ProviderModule"), ProviderModuleName, GEngineIni))
				{
					TSharedPtr<IAnalyticsProvider> AnalyticsProvider;

					FString Name = GetAnalyticsProviderConfiguration("Name", true);

					if ( Name.IsEmpty() )
					{ 
						UE_LOG(LogStudioTelemetry, Error, TEXT("There must be a valid Name specified for analytics provider %s."), *ProviderSection);
						continue;
					}
					else if (Providers.Find(Name) )
					{
						UE_LOG(LogStudioTelemetry, Warning, TEXT("An analytics provider with name %s already exists."), *Name);
						continue;
					}

					// Try to create the analytics provider
					AnalyticsProvider = FAnalytics::Get().CreateAnalyticsProvider(FName(ProviderModuleName), FAnalyticsProviderConfigurationDelegate::CreateStatic(&GetAnalyticsProviderConfiguration));
	
					if (AnalyticsProvider.IsValid())
					{
						UE_LOG(LogStudioTelemetry, Display, TEXT("Created an analytics provider %s from module %s configuration %s [%s]"), *Name, *ProviderModuleName, *GEngineIni, *ProviderSection);
						Providers.Add(Name, AnalyticsProvider);
					}
					else
					{
						UE_LOG(LogStudioTelemetry, Warning, TEXT("Unable to create an analytics provider %s from module %s configuration %s [%s]"), *Name, *ProviderModuleName, *GEngineIni, *ProviderSection);
					}
				}
				else
				{
					UE_LOG(LogStudioTelemetry, Warning, TEXT("There must be a valid ProviderModule specified for analytics provider %s"), *ProviderSection);
				}
			}
		}
	}
}

bool FAnalyticsProviderMulticast::SetSessionID(const FString& InSessionID)
{
	SessionID = InSessionID;

	bool bResult = true;

	for (TProviders::TConstIterator it(Providers); it; ++it)
	{
		bResult &= (*it).Value->SetSessionID(InSessionID);
	}

	return bResult;
}

FString FAnalyticsProviderMulticast::GetSessionID() const
{
	return SessionID;
}

void FAnalyticsProviderMulticast::SetUserID(const FString& InUserID)
{
	UserID = InUserID;

	for (TProviders::TConstIterator it(Providers); it; ++it)
	{
		(*it).Value->SetUserID(InUserID);
	}
}

FString FAnalyticsProviderMulticast::GetUserID() const
{
	return UserID;
}

void FAnalyticsProviderMulticast::SetDefaultEventAttributes(TArray<FAnalyticsEventAttribute>&& Attributes)
{
	DefaultEventAttributes = Attributes;

	for (TProviders::TConstIterator it(Providers); it; ++it)
	{
		(*it).Value->SetDefaultEventAttributes(CopyTemp(DefaultEventAttributes));
	}
}

TArray<FAnalyticsEventAttribute> FAnalyticsProviderMulticast::GetDefaultEventAttributesSafe() const
{
	return DefaultEventAttributes;
}

int32 FAnalyticsProviderMulticast::GetDefaultEventAttributeCount() const
{
	return DefaultEventAttributes.Num();
}

FAnalyticsEventAttribute FAnalyticsProviderMulticast::GetDefaultEventAttribute(int AttributeIndex) const
{
	return DefaultEventAttributes[AttributeIndex];
}

bool FAnalyticsProviderMulticast::StartSession(const TArray<FAnalyticsEventAttribute>& Attributes)
{
	bool bResult = true;

	for (TProviders::TConstIterator it(Providers);it;++it)
	{
		bResult &= (*it).Value->StartSession(Attributes);
	}
	return bResult;
}

void FAnalyticsProviderMulticast::EndSession()
{
	for (TProviders::TConstIterator it(Providers);it;++it)
	{
		TSharedPtr<IAnalyticsProvider> Provider = (*it).Value;

		Provider->EndSession();
		Provider.Reset();
	}

	Providers.Reset();
}

void FAnalyticsProviderMulticast::FlushEvents()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FAnalyticsProviderMulticast::FlushEvents);

	for (TProviders::TConstIterator it(Providers); it; ++it)
	{
		(*it).Value->FlushEvents();
	}

	// It is quite likely that one of the analytics providers is sending data via the FHttpManager so we
	// need to flush that as well to make sure that the message is sent. 
	if (FHttpModule* HttpModule = FModuleManager::GetModulePtr<FHttpModule>("HTTP"))
	{
		FHttpManager& HttpManager = HttpModule->GetHttpManager();
		HttpManager.Flush(EHttpFlushReason::FullFlush);
	}
}

void FAnalyticsProviderMulticast::SetRecordEventCallback(OnRecordEvent Callback)
{
	RecordEventCallback = Callback;
}

void FAnalyticsProviderMulticast::RecordEvent(const FString& EventName, const TArray<FAnalyticsEventAttribute>& Attributes)
{
#if UE_BUILD_DEBUG || UE_BUILD_DEVELOPMENT
	// Expose events that have duplicate aatibute names. This is is not handled by the analytics backends in any reliable way.
	for (int32 index0 = 0; index0 < Attributes.Num(); ++index0)
	{
		for (int32 index1 = index0 + 1; index1 < Attributes.Num(); ++index1)
		{
			checkf(Attributes[index0].GetName() != Attributes[index1].GetName(), TEXT("Duplicate Attributes Found For Event %s %s==%s"), *EventName, *Attributes[index0].GetName(), *Attributes[index1].GetName());
		}
	}
#endif

	for (TProviders::TConstIterator it(Providers); it; ++it)
	{
		(*it).Value->RecordEvent(EventName, Attributes);
	}

	if (RecordEventCallback)
	{
		// Notify any callbacks
		RecordEventCallback(EventName, Attributes);
	}
}
