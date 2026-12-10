// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "CQTest.h"
#include "DataConsoleVariableAssetListener.h"
#include "DataConsoleVariableRegistrar.h"
#include "DataConsoleVariableScanner.h"
#include "DataConsoleVariableTestHelpers.h"
#include "Engine/DataTable.h"

using namespace DataDrivenConsoleVariables::Tests;

TEST_CLASS(FDataConsoleVariableAssetListenerTests, "Plugins.DataDrivenConsoleVariables")
{
	TArray<TStrongObjectPtr<UObject>> CreatedAssets;

	AFTER_EACH()
	{
		IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();

		for (const TStrongObjectPtr<UObject>& CreatedAsset : CreatedAssets)
		{
			if (!CreatedAsset.IsValid())
			{
				continue;
			}

			UObject* Asset = CreatedAsset.Get();

			// Retract from the Asset Registry so anything that saw the matching AssetCreated stays consistent.
			AssetRegistry.AssetDeleted(Asset);

			GDataConsoleVariableRegistrar.UnregisterAssetByPath(FSoftObjectPath(Asset));

			Asset->ClearFlags(RF_Public | RF_Standalone);
			Asset->MarkAsGarbage();
		}

		CreatedAssets.Reset();
	}

	// Creates an asset in a real (unsaved) /Temp package so it has a stable object path and reports as an asset to the Asset Registry.
	UDataConsoleVariableAsset* CreateAsset(const FString& AssetName, TArray<FDataConsoleVariableDefinition> Definitions)
	{
		const FString PackageName = FString(TEXT("/Temp/DataDrivenConsoleVariablesTests/")) + AssetName;
		UPackage* Package = CreatePackage(*PackageName);

		UDataConsoleVariableAsset* Asset = NewObject<UDataConsoleVariableAsset>(Package, *AssetName, RF_Public | RF_Standalone);
		Asset->ConsoleVariables = MoveTemp(Definitions);

		Package->SetDirtyFlag(false);

		CreatedAssets.Emplace(Asset);
		return Asset;
	}

	TEST_METHOD(SyncAssetsByData_RegistersMatchingAssets)
	{
		const FString Name = MakeVariableName(TEXT("BatchRegistered"));

		UDataConsoleVariableAsset* Asset = CreateAsset(TEXT("BatchRegistered"), { MakeIntDefinition(Name, 11) });

		DataDrivenConsoleVariables::SyncAssetsByData({ FAssetData(Asset) });

		IConsoleVariable* Variable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(11, Variable->GetInt()));
	}

	TEST_METHOD(SyncAssetsByData_IgnoresOtherAssetTypes)
	{
		const FAssetData UnrelatedAssetData(
			TEXT("/Temp/DataDrivenConsoleVariablesTests/Unrelated"),
			TEXT("/Temp/DataDrivenConsoleVariablesTests/Unrelated.Unrelated"),
			UDataTable::StaticClass()->GetClassPathName());

		DataDrivenConsoleVariables::SyncAssetsByData({ UnrelatedAssetData });

		ASSERT_THAT(IsFalse(IsRegistered(MakeVariableName(TEXT("Unrelated")))));
	}

	TEST_METHOD(SyncAssetsByData_ResolvesNameCollisionsByObjectPathOrder)
	{
		const FString Name = MakeVariableName(TEXT("BatchCollision"));

		// Deliberately created and passed in reverse order, the contract is that the lexicographically first object path wins regardless of the order the Asset Registry reported them in.
		UDataConsoleVariableAsset* LaterAsset = CreateAsset(TEXT("ZZZ_BatchCollision"), { MakeIntDefinition(Name, 2) });
		UDataConsoleVariableAsset* EarlierAsset = CreateAsset(TEXT("AAA_BatchCollision"), { MakeIntDefinition(Name, 1) });

		TestRunner->SetSuppressLogWarnings();

		DataDrivenConsoleVariables::SyncAssetsByData({ FAssetData(LaterAsset), FAssetData(EarlierAsset) });

		IConsoleVariable* Variable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(1, Variable->GetInt()));
	}

	TEST_METHOD(UnregisterAssetsByData_RemovesMatchingAssets)
	{
		const FString Name = MakeVariableName(TEXT("BatchUnregistered"));

		UDataConsoleVariableAsset* Asset = CreateAsset(TEXT("BatchUnregistered"), { MakeIntDefinition(Name, 4) });

		DataDrivenConsoleVariables::SyncAssetsByData({ FAssetData(Asset) });
		ASSERT_THAT(IsTrue(IsRegistered(Name)));

		DataDrivenConsoleVariables::UnregisterAssetsByData({ FAssetData(Asset) });

		ASSERT_THAT(IsFalse(IsRegistered(Name)));
	}

	TEST_METHOD(Listener_RegistersAssetAddedAfterStartup)
	{
		const FString Name = MakeVariableName(TEXT("AddedAfterStartup"));

		FDataConsoleVariableAssetListener Listener;
		Listener.Start();

		UDataConsoleVariableAsset* Asset = CreateAsset(TEXT("AddedAfterStartup"), { MakeIntDefinition(Name, 21) });

		FAssetRegistryModule::GetRegistry().AssetCreated(Asset);

		IConsoleVariable* Variable = FindVariable(Name);
		ASSERT_THAT(IsNotNull(Variable));
		ASSERT_THAT(AreEqual(21, Variable->GetInt()));

		Listener.Stop();
	}

	TEST_METHOD(Listener_UnregistersAssetRemovedAfterStartup)
	{
		const FString Name = MakeVariableName(TEXT("RemovedAfterStartup"));

		FDataConsoleVariableAssetListener Listener;
		Listener.Start();

		UDataConsoleVariableAsset* Asset = CreateAsset(TEXT("RemovedAfterStartup"), { MakeIntDefinition(Name, 31) });

		IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();
		AssetRegistry.AssetCreated(Asset);
		ASSERT_THAT(IsTrue(IsRegistered(Name)));

		AssetRegistry.AssetDeleted(Asset);

		ASSERT_THAT(IsFalse(IsRegistered(Name)));

		Listener.Stop();
	}
};

#endif // WITH_DEV_AUTOMATION_TESTS
