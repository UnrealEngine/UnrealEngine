// Copyright Epic Games, Inc. All Rights Reserved.

#include "Engine/Engine.h"
#include "EngineAnalytics.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "IAnalyticsProviderET.h"

#include "ToolsetCore/WorldContextResolver.h"
#include "ToolsetRegistry/ToolsetRegistryAnalytics.h"

namespace UE::ToolsetRegistry::Private
{
	UObject* ResolveWorldContextFromEngine()
	{
		if (!GEngine)
		{
			return nullptr;
		}
		for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
		{
			if (WorldContext.WorldType == EWorldType::Game ||
				WorldContext.WorldType == EWorldType::PIE)
			{
				return WorldContext.World();
			}
		}
		return nullptr;
	}
}

class FToolsetRegistryEngineModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		UE::Toolset::SetWorldContextResolver(
			&UE::ToolsetRegistry::Private::ResolveWorldContextFromEngine);
		UE::ToolsetRegistry::Analytics::SetCaptureProjectId([]() -> FString
		{
			if (FEngineAnalytics::IsAvailable())
			{
				for (const FAnalyticsEventAttribute& Attribute : FEngineAnalytics::GetProvider().GetDefaultEventAttributesSafe())
				{
					if (Attribute.GetName() == TEXT("UEFNProjectId"))
					{
						return Attribute.GetValue();
					}
				}
			}
			return {};
		});
		UE::ToolsetRegistry::Analytics::SetCanRecordEvent([](FStringView) { return FEngineAnalytics::IsAvailable(); });
		UE::ToolsetRegistry::Analytics::SetRecordEvent([](const FString& EventName, const TArray<FAnalyticsEventAttribute>& Attributes)
		{
			if (FEngineAnalytics::IsAvailable())
			{
				FEngineAnalytics::GetProvider().RecordEvent(FString(EventName), Attributes);
			}
		});
	}

	virtual void ShutdownModule() override
	{
		UE::ToolsetRegistry::Analytics::SetRecordEvent({});
		UE::ToolsetRegistry::Analytics::SetCanRecordEvent({});
		UE::ToolsetRegistry::Analytics::SetCaptureProjectId({});
		UE::Toolset::SetWorldContextResolver({});
	}
};

IMPLEMENT_MODULE(FToolsetRegistryEngineModule, ToolsetRegistryEngine);
