// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTestUtils.h"

#include "Engine/CoreSettings.h"
#include "Engine/Engine.h"
#include "Engine/World.h"

#include "EntityPrefab.h"
#include "ExecutionManager.h"
#include "LevelEntity.h"
#include "Listenable.h"
#include "Net/NetPushModelHelpers.h"
#include "SimulationEntity.h"
#include "SpatialMath/Transform.h"
#include "TransformEntityComponent.h"

#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMNames.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#if WITH_EDITOR
#include "AssetToolsModule.h"
#include "DataStorage/Features.h"
#include "StaticMeshCompiler.h"

#include "AssetRegistry/AssetRegistryModule.h"

#include "Editor/UnrealEd/Public/PackageTools.h"
#endif

#include "EntityTestSuite.test_component.gen.ipp"
#include "EntityTestSuite.test_component_2.gen.ipp"
#include "EntityTestSuite.derived_test_component.gen.ipp"
#include "EntityTestSuite.second_derived_test_component.gen.ipp"
#include "EntityTestSuite.lambda_test_component.gen.ipp"
#include "EntityTestSuite.lambda_test_component_2.gen.ipp"
#include "EntityTestSuite.test_prefab_component.gen.ipp"
#include "EntityTestSuite.test_prefab_entity.gen.ipp"
#include "EntityTestSuite.unset_property_component.gen.ipp"
#include "EntityTestSuite.property_component.gen.ipp"
#include "EntityTestSuite.test_entity.gen.ipp"
#include "EntityTestSuite.derived_test_entity.gen.ipp"
#include "EntityTestSuite.overridden_test_entity.gen.ipp"
#include "EntityTestSuite.field_access_test_entity.gen.ipp"
#include "EntityTestSuite.transient_test_type.gen.ipp"
#include "EntityTestSuite.transform_intrinsic_test_component.gen.ipp"

namespace verse {

TEST_ENTITY_IMPL();

test_entity::test_entity()
{
}

DERIVED_TEST_ENTITY_IMPL();

derived_test_entity::derived_test_entity()
{
}

OVERRIDDEN_TEST_ENTITY_IMPL();

overridden_test_entity::overridden_test_entity()
{
}

FIELD_ACCESS_TEST_ENTITY_IMPL();

field_access_test_entity::field_access_test_entity()
{
}

}

namespace FEntityTestHelpers
{
	static int32 CVarEntityTestDebugBreakAndReturnOnFailure = 1;
	static FAutoConsoleVariableRef CVarUseIrisReplicationRef(TEXT("Entity.Test.DebugBreakAndReturnOnFailure"), CVarEntityTestDebugBreakAndReturnOnFailure, TEXT("Triggers a debug break and returns on a test failure. Intended to be used for native debugging while live-coding."), ECVF_Default);

	bool ShouldDebugBreakAndReturnOnFailure()
	{
		return CVarEntityTestDebugBreakAndReturnOnFailure > 0;
	}

	void RemoveTedsEntityData(verse::entity* Entity)
	{
#if WITH_EDITOR
		using namespace UE::Editor::DataStorage;
		ICompatibilityProvider* DataStorageCompatibility = GetMutableDataStorageFeature<ICompatibilityProvider>(CompatibilityFeatureName);
		ICoreProvider* DataStorageInterface = GetMutableDataStorageFeature<ICoreProvider>(StorageFeatureName);
				
		if (DataStorageCompatibility != nullptr && DataStorageInterface != nullptr)
		{
			DataStorageCompatibility->RemoveCompatibleObject(Entity);
		}
#endif
	}

	FBoolProperty* FindVerseLogicField(FAutomationTestBase& Test, TNotNull<UObject*> Object, const FString& VerseFieldName)
	{
		for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
		{
			const FString VerseName = Verse::Names::UEPropToVerseFName(It->GetFName()).ToString();
			if (VerseName == VerseFieldName || VerseName.EndsWith(TEXT(")") + VerseFieldName))
			{
				FBoolProperty* BoolProperty = CastField<FBoolProperty>(*It);
				Test.TestNotNull(FString::Printf(TEXT("%s is a logic field (found %s)"), *VerseFieldName, *It->GetClass()->GetName()), BoolProperty);
				return BoolProperty;
			}
		}
		Test.AddError(FString::Printf(TEXT("No field named %s on %s"), *VerseFieldName, *Object->GetClass()->GetName()));
		return nullptr;
	}

	void SetReplicatedLogicField(FAutomationTestBase& Test, TNotNull<UObject*> Object, const FString& VerseFieldName, bool bValue)
	{
		if (FBoolProperty* Property = FindVerseLogicField(Test, Object, VerseFieldName))
		{
			UObject* Container = Object;
			Property->SetPropertyValue_InContainer(Container, bValue);
		}
	}

	void NotifyReplicatedLogicField(FAutomationTestBase& Test, TNotNull<UObject*> Object, const FString& VerseFieldName)
	{
		FBoolProperty* Property = FindVerseLogicField(Test, Object, VerseFieldName);
		if (Property == nullptr)
		{
			return;
		}
		UFunction* RepNotify = Object->FindFunction(Property->GetRepNotifyFunc());
		if (!Test.TestNotNull(FString::Printf(TEXT("%s names a RepNotify function (%s)"), *VerseFieldName, *Property->GetRepNotifyFunc().ToString()), RepNotify))
		{
			return;
		}
		// The Verse-bound RepNotify reports a one-byte parameter, where the replication layer passes the property's
		// previous value. The native OnRep does not read it, so a zeroed frame stands in; null would crash.
		TArray<uint8> Parms;
		Parms.SetNumZeroed(RepNotify->ParmsSize);
		if (RepNotify->ParmsSize > 0)
		{
			RepNotify->InitializeStruct(Parms.GetData());
		}
		Object->ProcessEvent(RepNotify, RepNotify->ParmsSize > 0 ? Parms.GetData() : nullptr);
		if (RepNotify->ParmsSize > 0)
		{
			RepNotify->DestroyStruct(Parms.GetData());
		}
	}

	void WriteLocalTransformProperty(FAutomationTestBase& Test, TNotNull<verse::transform_component*> TransformComponent, const FTransform& NewLocalTransform)
	{
		const FStructProperty* Property = CastField<FStructProperty>(verse::transform_component::StaticClass()->FindPropertyByName(Verse::Names::VersePropToUEFName(TEXT("LocalTransformInternal"))));
		if (!Test.TestNotNull(TEXT("transform_component stores its local transform in a struct property"), Property)
			|| !Test.TestTrue(TEXT("transform_component's local transform property holds a transform"), Property->Struct == StaticStruct<FVTransform>()))
		{
			return;
		}
		UObject* Container = TransformComponent;
		*Property->ContainerPtrToValuePtr<FVTransform>(Container) = VerseSpatialMath::CreateFromFTransform(NewLocalTransform);
		if (Property->RepIndex != INDEX_NONE)
		{
			UNetPushModelHelpers::MarkPropertyDirtyFromRepIndex(Container, Property->RepIndex, Property->GetFName());
		}
	}

#if WITH_EDITOR
	FScopedAsyncStaticMeshCompilation::FScopedAsyncStaticMeshCompilation()
		: AsyncCompilationCVar(TEXT("Editor.AsyncStaticMeshCompilation"), 1)
	{
	}

	FScopedAsyncStaticMeshCompilation::~FScopedAsyncStaticMeshCompilation() = default;

	bool FScopedAsyncStaticMeshCompilation::IsActive() const
	{
		return FStaticMeshCompilingManager::Get().IsAsyncStaticMeshCompilationEnabled();
	}
#endif // WITH_EDITOR

	FEntityTestContext::FEntityTestContext(EWorldType::Type TestWorldType, bool bSetAsGWorld, bool bBeginPlay)
	{
#if WITH_EDITOR
		TestWorld = UWorld::CreateWorld(TestWorldType, false, FName(TEXT("EntityTestWorld")));

		UPackage* Package = TestWorld->GetPackage();
		Package->SetFlags(RF_Transient | RF_Public);
		Package->AddToRoot();

		FWorldContext& WorldContext = GEngine->CreateNewWorldContext(TestWorld->WorldType);
		WorldContext.SetCurrentWorld(TestWorld);

		TestWorld->InitializeActorsForPlay(FURL());

		if (bBeginPlay)
		{
			TestWorld->BeginPlay();
		}

		if (bSetAsGWorld)
		{
			OldGWorld = GWorld;
			GWorld = TestWorld;
		}
#endif
	}

	FEntityTestContext::~FEntityTestContext()
	{
#if WITH_EDITOR
		if (!TestWorld)
		{
			return;
		}

		if (OldGWorld != nullptr)
		{
			GWorld = OldGWorld;
		}

		UPackage* Package = TestWorld->GetPackage();

		TestWorld->RemoveFromRoot();
		TestWorld->DestroyWorld(false);
		GEngine->DestroyWorldContext(TestWorld);
		TestWorld->MarkAsGarbage();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		Package->RemoveFromRoot();

		TArray<UPackage*> PackagesToUnload;
		PackagesToUnload.Add(Package);
		UPackageTools::UnloadPackages(PackagesToUnload);
#endif
	}

	static const TCHAR* const ScopedVerseCallerPackageName = TEXT("EntityTestSuiteScopedVerseCaller");
	static const TCHAR* const ScopedVerseCallerModulePath = TEXT("/verse.org/EntityTestSuiteScopedVerseCaller");

	FScopedVerseCaller::FScopedVerseCaller()
	{
		using namespace UE::VersePathRegistry;
		using namespace UE::Core;

		FRegistryBuilder RegistryBuilder{FName(ScopedVerseCallerPackageName)};
		RegistryBuilder.RegisterPath({ .Path = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		RegistryBuilder.RegisterPath({ .Path = FStrongVersePath(ScopedVerseCallerModulePath), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
		FVersePathRegistry::Get().RegisterPackagePaths(RegistryBuilder);

		// The registry holds the path record while the package is registered, so the weak path stays valid until the destructor.
		CallerPath = FStrongVersePath(ScopedVerseCallerModulePath).ToWeak();
	}

	FScopedVerseCaller::~FScopedVerseCaller()
	{
		UE::VersePathRegistry::FVersePathRegistry::Get().UnregisterPackagePaths(FName(ScopedVerseCallerPackageName));
	}

	UEntityPrefab* LoadPrefabAsset(const FString& PackagePath, const FString& PrefabAssetName)
	{
#if WITH_EDITOR
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::GetModuleChecked<FAssetRegistryModule>("AssetRegistry");
		IAssetRegistry& AssetRegistry = AssetRegistryModule.Get();

		// Get the full path of the asset
		FSoftObjectPath PrefabAssetSoftPath;
		{
			FName AssetName(*PrefabAssetName);

			const FName AssetPackagePath = FName(PackagePath / AssetName.ToString());
			PrefabAssetSoftPath = FSoftObjectPath(FTopLevelAssetPath(AssetPackagePath, AssetName));
		}

		FAssetData PrefabAssetData = AssetRegistry.GetAssetByObjectPath(PrefabAssetSoftPath, true);
		UObject* PrefabAssetObject = PrefabAssetData.GetAsset();

		UE_CLOGF(PrefabAssetObject==nullptr, LogEntity, Error, "Failed to load: %ls//%ls", *PackagePath, *PrefabAssetName);

		return Cast<UEntityPrefab>(PrefabAssetObject);
#else
		UE_LOGF(LogEntity, Error, "LoadPrefabAsset only works in editor builds");
		return nullptr;
#endif // WITH_EDITOR
	};
}

// Replication tests use the PIE workflow so they can only be run with editor code
#if WITH_EDITOR

FSetupEntityNetTests::FSetupEntityNetTests()
{
	//nothing
}

FSetupEntityNetTests::FSetupEntityNetTests(EReplicationSystem RepSystem)
{
	SetReplicationSystem(RepSystem);
}

FSetupEntityNetTests::~FSetupEntityNetTests()
{
	ensureMsgf(TempCVars.IsEmpty(), TEXT("Missing call to AfterEach caused CVars to leak"));

	if (OnPostLoadMapHandle.IsValid())
	{
		FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(OnPostLoadMapHandle);
		OnPostLoadMapHandle.Reset();
	}
}

void FSetupEntityNetTests::BeforeEach()
{
	UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
}

void FSetupEntityNetTests::AfterEach()
{
	// The same CVar can be overridden more than once in one test.
	while (!TempCVars.IsEmpty())
	{
		TempCVars.Pop(EAllowShrinking::No);
	}

	UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);

	if (OnPostLoadMapHandle.IsValid())
	{
		FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(OnPostLoadMapHandle);
		OnPostLoadMapHandle.Reset();
	}
}

void FSetupEntityNetTests::SetReplicationSystem(EReplicationSystem RepSystem)
{
	if (RepSystem == EReplicationSystem::Iris)
	{
		AddTempCVar(TEXT("net.Iris.UseIrisReplication"), true);
		AddTempCVar(TEXT("net.Iris.UseNetEntityFactory"), true);
        AddTempCVar(TEXT("net.IsPushModelEnabled"), true);
	}
	else if (RepSystem == EReplicationSystem::Generic)
	{
		AddTempCVar(TEXT("net.Iris.UseIrisReplication"), false);
		AddTempCVar(TEXT("net.Iris.UseNetEntityFactory"), false);
	}
}

void FSetupEntityNetTests::OnTestWorldCreated(UE::Net::FTestWorlds& TestWorld)
{
	TestWorldPtr = &TestWorld;

	auto CreateRootEntities = [](UWorld* LoadedWorld)
	{
		// The simulation entity actor is spawned eagerly by USimulationEntitySubsystem::PostInitialize. Verify it's there.
		ensureMsgf(ASimulationEntity::GetSimulationEntityActor(LoadedWorld), TEXT("Loaded world's SimEntity should have been created"));

		TNotNull<ALevelEntity*> LevelEntity = ALevelEntity::GetOrCreateLevelEntityActor(LoadedWorld->PersistentLevel);
	};

	// Create the server's root entities
	CreateRootEntities(TestWorld.Server.GetWorld());

	TestWorld.PreGlobalTickDelegate.AddLambda([](float TickSeconds)
	{
		// Tick the ExecutionManager manually since it's hooked to EngineLoop::Tick and test worlds only ticks the UWorld's
		FExecutionManager::Get().Execute(); 

		// Tick the AsyncLoader here for a max of 5ms. Normally it is triggered from UEditorEngine::Tick
		ProcessAsyncLoading(true, false/*GAsyncLoadingUseFullTimeLimit*/, 5.f / 1000.f);
	});

	OnPostLoadMapHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddLambda([this, CreateRootEntities](UWorld* LoadedWorld)
	{
		// This callback gets triggered for the client's default world before it transitions to the server's game world.
		// Distinguish between those by looking at the NetDriver.
		if (LoadedWorld->NetDriver)
		{
			// Create the client's root entities
			CreateRootEntities(LoadedWorld);

			if (PostLoadMapFunctor && TestWorldPtr)
			{
				const int32 ClientId = TestWorldPtr->FindClientIdFromWorld(LoadedWorld);
				if (ClientId != INDEX_NONE)
				{
					PostLoadMapFunctor(LoadedWorld, ClientId);
				}
			}
		}
	});
}

void FSetupEntityNetTests::AddTempCVar(const TCHAR* CVar, int32 Value)
{
	TempCVars.Emplace(TUniquePtr<UE::Net::FScopedCVarOverrideInt>(new UE::Net::FScopedCVarOverrideInt(CVar, Value)));
}
	
#endif //WITH_EDITOR
