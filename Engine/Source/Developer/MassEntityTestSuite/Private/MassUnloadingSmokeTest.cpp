// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/Processor.h"
#include "Mass/ObserverProcessor.h"
#include "MassUnloadingTestUtils.h"
#include "Modules/ModuleManager.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace FMassUnloadingSmokeTest
{

namespace UnloadingModule = UE::Mass::Test::UnloadingModule;

struct FUnloadingSmoke_LoadOnDemand : FAITestBase
{
	virtual bool InstantTest() override
	{
		IModuleInterface* Module = UnloadingModule::LoadTestTypesModule();
		AITEST_NOT_NULL("The sacrificial module is expected to load on demand and register its types", Module);
		AITEST_TRUE("The module manager is expected to report the sacrificial module as loaded"
			, FModuleManager::Get().IsModuleLoaded(UnloadingModule::ModuleName));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUnloadingSmoke_LoadOnDemand, "System.Mass.ModuleUnloading.Smoke.LoadOnDemand");

struct FUnloadingSmoke_TypesReachable : FAITestBase
{
	virtual bool InstantTest() override
	{
		AITEST_NOT_NULL("The sacrificial module is expected to load on demand", UnloadingModule::LoadTestTypesModule());

		UPackage* ScriptPackage = FindPackage(nullptr, UnloadingModule::ScriptPackagePath);
		AITEST_NOT_NULL("The sacrificial module's script package is expected to be resolvable", ScriptPackage);

		struct FExpectedStruct
		{
			const TCHAR* Name;
			const UScriptStruct* ExpectedBase;
		};
		const FExpectedStruct ExpectedStructs[] = {
			{ TEXT("MassUnloadingTestFragment_Int"), FMassFragment::StaticStruct() },
			{ TEXT("MassUnloadingTestFragment_Array"), FMassFragment::StaticStruct() },
			{ TEXT("MassUnloadingTestTag"), FMassTag::StaticStruct() },
			{ TEXT("MassUnloadingTestSparseFragment"), FMassSparseFragment::StaticStruct() },
			{ TEXT("MassUnloadingTestSharedFragment"), FMassSharedFragment::StaticStruct() },
		};
		for (const FExpectedStruct& Expected : ExpectedStructs)
		{
			const UScriptStruct* Struct = FindObject<UScriptStruct>(ScriptPackage, Expected.Name);
			AITEST_NOT_NULL(*FString::Printf(TEXT("Struct %s is expected to be reachable in the module's script package"), Expected.Name)
				, Struct);
			AITEST_TRUE(*FString::Printf(TEXT("Struct %s is expected to derive from %s"), Expected.Name, *Expected.ExpectedBase->GetName())
				, Struct->IsChildOf(Expected.ExpectedBase));
		}

		const UClass* AutoProcessorClass = FindObject<UClass>(ScriptPackage, TEXT("MassUnloadingTestAutoProcessor"));
		AITEST_NOT_NULL("The auto-registered processor class is expected to be reachable", AutoProcessorClass);
		AITEST_TRUE("The auto-registered processor class is expected to derive from UMassProcessor"
			, AutoProcessorClass->IsChildOf(UMassProcessor::StaticClass()));
		const UMassProcessor* AutoProcessorCDO = Cast<UMassProcessor>(AutoProcessorClass->GetDefaultObject());
		AITEST_NOT_NULL("The auto-registered processor class is expected to have a UMassProcessor CDO", AutoProcessorCDO);
		AITEST_TRUE("The auto-registered processor is expected to opt into the global processor list"
			, AutoProcessorCDO->ShouldAutoAddToGlobalList());

		const UClass* DynamicProcessorClass = FindObject<UClass>(ScriptPackage, TEXT("MassUnloadingTestDynamicProcessor"));
		AITEST_NOT_NULL("The dynamic processor class is expected to be reachable", DynamicProcessorClass);
		AITEST_TRUE("The dynamic processor class is expected to derive from UMassProcessor"
			, DynamicProcessorClass->IsChildOf(UMassProcessor::StaticClass()));
		const UMassProcessor* DynamicProcessorCDO = Cast<UMassProcessor>(DynamicProcessorClass->GetDefaultObject());
		AITEST_NOT_NULL("The dynamic processor class is expected to have a UMassProcessor CDO", DynamicProcessorCDO);
		AITEST_FALSE("The dynamic processor is expected to stay out of the global processor list"
			, DynamicProcessorCDO->ShouldAutoAddToGlobalList());

		const UClass* ObserverClass = FindObject<UClass>(ScriptPackage, TEXT("MassUnloadingTestObserver"));
		AITEST_NOT_NULL("The observer processor class is expected to be reachable", ObserverClass);
		AITEST_TRUE("The observer processor class is expected to derive from UMassObserverProcessor"
			, ObserverClass->IsChildOf(UMassObserverProcessor::StaticClass()));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUnloadingSmoke_TypesReachable, "System.Mass.ModuleUnloading.Smoke.TypesReachable");

struct FUnloadingSmoke_MassFreePackageBroadcast : FAITestBase
{
	virtual bool InstantTest() override
	{
		// load the sacrificial module first so Mass-side registrations exist and could be
		// erroneously swept by a broadcast that should not concern them
		AITEST_NOT_NULL("The sacrificial module is expected to load on demand", UnloadingModule::LoadTestTypesModule());

		// AITestSuite hosts no Mass element or processor types, so an unload notification
		// for its script package must leave all Mass registrations untouched
		AITEST_TRUE("Broadcasting unload for a loaded, Mass-free script package is expected to succeed"
			, UnloadingModule::BroadcastUnloadFor(FName(TEXT("/Script/AITestSuite"))));

		AITEST_TRUE("The sacrificial module is expected to still be loaded after an unrelated unload broadcast"
			, FModuleManager::Get().IsModuleLoaded(UnloadingModule::ModuleName));

		UPackage* ScriptPackage = FindPackage(nullptr, UnloadingModule::ScriptPackagePath);
		AITEST_NOT_NULL("The sacrificial module's script package is expected to survive an unrelated unload broadcast", ScriptPackage);
		AITEST_NOT_NULL("The sacrificial module's types are expected to survive an unrelated unload broadcast"
			, FindObject<UScriptStruct>(ScriptPackage, TEXT("MassUnloadingTestFragment_Int")));

		// an unresolvable package path is expected to be rejected without broadcasting
		AITEST_FALSE("Broadcasting unload for an unresolvable package is expected to be rejected"
			, UnloadingModule::BroadcastUnloadFor(FName(TEXT("/Script/MassUnloadingTestModuleDoesNotExist"))));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FUnloadingSmoke_MassFreePackageBroadcast, "System.Mass.ModuleUnloading.Smoke.MassFreePackageBroadcast");

} // namespace FMassUnloadingSmokeTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
