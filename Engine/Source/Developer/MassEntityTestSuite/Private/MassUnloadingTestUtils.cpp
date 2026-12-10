// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassUnloadingTestUtils.h"
#include "Mass/ModuleElementLedger.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace UE::Mass::Test::UnloadingModule
{

const FName ModuleName(TEXT("MassUnloadingTestModule"));
const TCHAR* const ScriptPackagePath = TEXT("/Script/MassUnloadingTestModule");

IModuleInterface* LoadTestTypesModule()
{
	IModuleInterface* Module = FModuleManager::Get().LoadModule(ModuleName);
	if (Module == nullptr)
	{
		return nullptr;
	}

	// verify the module's compiled-in UObjects actually registered
	UPackage* ScriptPackage = FindPackage(nullptr, ScriptPackagePath);
	if (ScriptPackage == nullptr)
	{
		return nullptr;
	}
	if (FindObject<UScriptStruct>(ScriptPackage, TEXT("MassUnloadingTestFragment_Int")) == nullptr
		|| FindObject<UClass>(ScriptPackage, TEXT("MassUnloadingTestAutoProcessor")) == nullptr)
	{
		return nullptr;
	}

	return Module;
}

bool BroadcastUnloadFor(TConstArrayView<FName> ScriptPackagePaths)
{
	TArray<UPackage*, TInlineAllocator<8>> Packages;
	Packages.Reserve(ScriptPackagePaths.Num());
	for (const FName PackagePath : ScriptPackagePaths)
	{
		UPackage* Package = FindPackage(nullptr, *PackagePath.ToString());
		if (Package == nullptr)
		{
			return false;
		}
		Packages.Add(Package);
	}

	FCoreUObjectDelegates::CompiledInUObjectsRemovedDelegate.Broadcast(Packages);
	return true;
}

bool BroadcastUnloadFor(const FName ScriptPackagePathName)
{
	return BroadcastUnloadFor(MakeArrayView(&ScriptPackagePathName, 1));
}

void BroadcastRegisteredFor(const FName InModuleName)
{
	FCoreUObjectDelegates::CompiledInUObjectsRegisteredDelegate.Broadcast(InModuleName, ECompiledInUObjectsRegisteredStatus::PostCDO);
}

bool RestoreFodderPackageLedgerRecord(const FName FodderPackageName)
{
	if (ModuleElementLedger::IsPackageMassRelevant(FodderPackageName) == false)
	{
		BroadcastRegisteredFor(ModuleName);
	}
	return ModuleElementLedger::IsPackageMassRelevant(FodderPackageName);
}

} // namespace UE::Mass::Test::UnloadingModule
