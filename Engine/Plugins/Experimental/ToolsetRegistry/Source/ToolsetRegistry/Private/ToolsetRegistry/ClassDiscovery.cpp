// Copyright Epic Games, Inc. All Rights Reserved.

#include "ToolsetRegistry/ClassDiscovery.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Containers/Set.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/TopLevelAssetPath.h"

#include "ToolsetRegistry/Module.h"

namespace UE::ToolsetRegistry
{
	TArray<FSoftClassPath> GetDerivedClasses(UClass* BaseClass)
	{
		TArray<FSoftClassPath> DerivedClasses;
		if (!BaseClass)
		{
			UE_LOGF(LogToolsetRegistry, Warning, "GetDerivedClasses called with null base class");
			return DerivedClasses;
		}

		FAssetRegistryModule& AssetRegistryModule =
			FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		TSet<FTopLevelAssetPath> DerivedNames;
		AssetRegistry.GetDerivedClassNames({ BaseClass->GetClassPathName() }, {}, DerivedNames);

		for (const FTopLevelAssetPath& DerivedName : DerivedNames)
		{
			// Skip skeleton classes (Blueprint-internal) but keep every other derived class.
			if (!DerivedName.GetAssetName().ToString().StartsWith(TEXT("SKEL_")))
			{
				DerivedClasses.Add(FSoftClassPath(DerivedName.ToString()));
			}
		}
		return DerivedClasses;
	}
}
