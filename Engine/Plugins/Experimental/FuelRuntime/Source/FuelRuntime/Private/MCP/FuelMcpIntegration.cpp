// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FuelMcpIntegration.h"

#include "Fuel.h"
#include "ToolsetCore/ToolsetProvider.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "ToolsetRegistry/UToolsetRegistry.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

namespace UE::Fuel::MCP
{
	bool RegisterToolsetClass(UClass* ToolsetClass)
	{
		if (!ToolsetClass)
		{
			UE_LOGF(LogFuel, Warning, "Fuel MCP: null toolset class");
			return false;
		}
		if (!UToolsetRegistry::IsAvailable())
		{
			UE_LOGF(LogFuel, Warning,
				"Fuel MCP: RegisterToolsetClass called before the ToolsetRegistry module is available");
			return false;
		}

		// A toolset plugin's module may already have registered its own classes from StartupModule
		// (the ToolsetRegistry self-registration path). Skip those so the discovery scan stays
		// idempotent and doesn't trip the registry's "already registered" warning; the scan still
		// covers classes whose module didn't self-register — including Fuel's own toolsets.
		if (UToolsetRegistry::IsToolsetClassRegistered(ToolsetClass))
		{
			return true;
		}

		// Delegate to the sanctioned public entry point. It bakes the toolset's manifest entry
		// from UFunction metadata (editor builds, which is what Fuel is) or loads the
		// pre-baked manifest (cooked), constructs the FFunctionLibraryToolset, skips toolsets with
		// no AICallable tools, and registers with the process-wide FToolsetRegistry.
		UToolsetRegistry::RegisterToolsetClass(ToolsetClass);

		const bool bRegistered = UToolsetRegistry::IsToolsetClassRegistered(ToolsetClass);
		if (bRegistered)
		{
			UE_LOGF(LogFuel, Display, "Fuel MCP: registered toolset '%ls'", *ToolsetClass->GetName());
		}
		return bRegistered;
	}

	void RegisterToolsetClasses(TFunctionRef<bool(const UClass&)> Filter)
	{
		for (TObjectIterator<UClass> ClassIt; ClassIt; ++ClassIt)
		{
			UClass* ToolsetClass = *ClassIt;
			if (ToolsetClass->HasAnyClassFlags(CLASS_Abstract))
			{
				continue;
			}
			if (ToolsetClass == UToolsetDefinition::StaticClass()
				|| !ToolsetClass->ImplementsInterface(UToolsetProvider::StaticClass()))
			{
				continue;
			}
			// Skip the registry's automation fixtures, which must never reach a live registry.
			const FString PackageName = ToolsetClass->GetOutermost()->GetName();
			if (PackageName == TEXT("/Script/ToolsetRegistryEditor")
				|| PackageName == TEXT("/Script/ToolsetCore"))
			{
				continue;
			}
			if (PackageName == TEXT("/Script/ToolsetRegistry"))
			{
				const FString ClassName = ToolsetClass->GetName();
				if (ClassName.Contains(TEXT("Test"), ESearchCase::CaseSensitive) ||
					ClassName.Contains(TEXT("Fake"), ESearchCase::CaseSensitive))
				{
					continue;
				}
			}
			if (Filter(*ToolsetClass))
			{
				RegisterToolsetClass(ToolsetClass);
			}
		}
	}
}
