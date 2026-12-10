// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SourceControlEditorHost.h"

#include "AnalyticsEventAttribute.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineAnalytics.h"
#include "Interfaces/IAnalyticsProvider.h"
#include "Kismet/KismetSystemLibrary.h"
#include "SourceControlHost.h"
#include "UObject/LinkerInstancingContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

static struct FSourceControlEditorHost final : ISourceControlHost
{
	virtual bool IsWorldPackage(UPackage* Package) const override
	{
		return UWorld::FindWorldInPackage(Package) != nullptr;
	}

	virtual UPackage* GetWorldPackage(const UObject* Object) const override
	{
		const UWorld* World = Object->GetWorld();
		return World ? World->GetPackage() : nullptr;
	}

	virtual void GetWorldPackagesUsingExternalPaths(const TSet<FString>& ExternalPaths, TSet<UPackage*>& OutPackages) const override
	{
		for (TObjectIterator<ULevel> LevelIt; LevelIt; ++LevelIt)
		{
			ULevel* Level = *LevelIt;
			if (Level->IsUsingExternalActors() && ExternalPaths.Contains(ULevel::GetExternalActorsPath(Level->GetPackage())))
			{
				OutPackages.Add(Level->GetWorld()->GetPackage());
			}
			if (Level->IsUsingExternalObjects())
			{
				for (const FString& ExternalObjectPath : ULevel::GetExternalObjectsPaths(Level->GetPackage()->GetName()))
				{
					if (ExternalPaths.Contains(ExternalObjectPath))
					{
						OutPackages.Add(Level->GetWorld()->GetPackage());
					}
				}
			}
		}
	}

	virtual void PrepareLoadForDiff(FLinkerInstancingContext& Context) const override
	{
		Context.AddTag(ULevel::DontLoadExternalObjectsTag);
	}

	virtual bool RecordAnalyticsEvent(const FString& EventName, const TArray<FAnalyticsEventAttribute>& Attributes) const override
	{
		if (!FEngineAnalytics::IsAvailable())
		{
			return false;
		}
		FEngineAnalytics::GetProvider().RecordEvent(EventName, Attributes);
		return true;
	}

	virtual void RaiseScriptError(const FString& Message) const override
	{
		UKismetSystemLibrary::RaiseScriptError(Message);
	}
} GSourceControlEditorHost;

ISourceControlHost& GetSourceControlEditorHost()
{
	return GSourceControlEditorHost;
}
