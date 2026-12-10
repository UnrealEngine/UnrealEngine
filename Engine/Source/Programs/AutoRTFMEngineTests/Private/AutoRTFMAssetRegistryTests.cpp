// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetRegistryModule.h"
#include "AutoRTFMAssetRegistryTestAsset.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h" // FCoreUObjectDelegates and object/package helpers

TEST_CASE_NAMED(FAutoRTFMAssetRegistryLoadedAssetTests, "AutoRTFM.AssetRegistry.LoadedAsset", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	UObject* Asset = NewObject<UAutoRTFMAssetRegistryTestAsset>(GetTransientPackage());

	FCoreUObjectDelegates::OnAssetLoaded.Broadcast(Asset);
}

TEST_CASE_NAMED(FAutoRTFMAssetRegistryPauseBackgroundProcessingScopeTests, "AutoRTFM.AssetRegistry.PauseBackgroundProcessingScope", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	IAssetRegistry::FPauseBackgroundProcessingScope PauseBackgroundProcessingScope;
}

TEST_CASE_NAMED(FAutoRTFMAssetRegistrySkipClassesLockTests, "AutoRTFM.AssetRegistry.SkipClassesLock", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext][SupportsAutoRTFM]")
{
	const TCHAR* PackageName = TEXT("/Temp/AutoRTFMAssetRegistryTests");
	UPackage* Package = CreatePackage(PackageName);
	UAutoRTFMAssetRegistryTestAsset* Asset = NewObject<UAutoRTFMAssetRegistryTestAsset>(
		Package,
		MakeUniqueObjectName(Package, UAutoRTFMAssetRegistryTestAsset::StaticClass(), TEXT("SkipClassesLockAsset")),
		RF_Public);
	REQUIRE(Asset->IsAsset());

	FAssetRegistryModule::AssetCreated(Asset);
}

#endif // WITH_EDITOR && WITH_DEV_AUTOMATION_TESTS
