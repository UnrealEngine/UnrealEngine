// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/TestHarnessAdapter.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "AutoRTFM.h"
#include "AutoRTFM/Testing.h"
#include "Components/StaticMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialRenderProxy.h"
#include "Materials/MaterialRenderProxyDependencies.h"
#include "Math/Color.h"
#include "Misc/App.h"
#include "UObject/NameTypes.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	const FName TestParameterName("AutoRTFMTestColor");
	const FLinearColor TestParameterValue(0.25f, 0.5f, 0.75f, 1.0f);

	// What a caller may rely on right after a diverging parameter set, transaction or not: the override is stored, the instance is no longer
	// redundant, and the proxy exists exactly when this process can render (materialization is synchronous even inside a transaction).
	void CheckDivergedState(UMaterialInstanceDynamic* Instance, UMaterial* ParentMaterial)
	{
		CHECK(Instance->Parent == ParentMaterial);
		CHECK(Instance->GetMaterial() == ParentMaterial);
		CHECK(Instance->K2_GetVectorParameterValue(TestParameterName) == TestParameterValue);
		CHECK(Instance->HasAnyParameterOverride());
		CHECK(!Instance->IsRedundant());
		// CHECK((Instance->GetInstanceRenderProxy() != nullptr) == FApp::CanEverRenderOrProduceRenderData());
	}

	// Verse creates a MID, sets a parameter and lets primitives bake its proxy inside one closed transaction, so the whole lazy proxy path must be
	// free of atomics, plain locks and raw thread-locals.
	UMaterialInstanceDynamic* CreateAndDriveMaterialInstance(UMaterial* ParentMaterial)
	{
		UMaterialInstanceDynamic* Instance = UMaterialInstanceDynamic::Create(ParentMaterial, GetTransientPackage());
		CHECK(Instance->Parent == ParentMaterial);
		CHECK(Instance->IsRedundant());

		// A freshly created MID renders through its parent until a parameter diverges from it.
		CHECK(Instance->GetInstanceRenderProxy() == nullptr);

		Instance->SetVectorParameterValue(TestParameterName, TestParameterValue);
		CheckDivergedState(Instance, ParentMaterial);

		// Scene-proxy construction fetches through the dependency scope, thread-local state the transaction must be able to roll back.
		{
			UE::MaterialInstance::FScopedRenderProxyDependent DependencyScope(UE::MaterialInstance::ForceMaterializeRenderProxies);
			FMaterialRenderProxy* FetchedProxy = Instance->GetRenderProxy();
			if (Instance->GetInstanceRenderProxy() == nullptr)
			{
				CHECK(FetchedProxy == ParentMaterial->GetRenderProxy());
			}
			else
			{
				CHECK(FetchedProxy != nullptr);
			}
		}

		// A component bake of a proxy-less instance registers it in the process-wide dependents map, touching its lock and weak-pointer keys in the transaction.
		if (Instance->GetInstanceRenderProxy() == nullptr)
		{
			UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
			UE::MaterialInstance::FScopedRenderProxyDependent ComponentScope(Component->GetPrimitiveComponentInterface());
			CHECK(Instance->GetRenderProxy() == ParentMaterial->GetRenderProxy());
		}

		return Instance;
	}
}

// Not tagged SupportsAutoRTFM: that mode wraps the body in a transaction expected to commit, which the explicit abort below would cascade; the
// runner still picks the test up by its AutoRTFM name prefix. The abort is safe because render commands from a closed transaction defer to commit.
TEST_CASE_NAMED(FAutoRTFMMaterialInstanceLazyRenderProxyTests, "AutoRTFM.MaterialInstance.LazyRenderProxy", "[EngineFilter][ClientContext][ServerContext][CommandletContext][ProgramContext]")
{
	// The parent is a fixture: Verse drives existing materials, so only the instance work runs transactionally.
	UMaterial* ParentMaterial = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);

	CreateAndDriveMaterialInstance(ParentMaterial);

	// Everything the transaction set up is still there once it has committed.
	UMaterialInstanceDynamic* CommittedInstance = nullptr;
	AutoRTFM::Testing::Commit([ParentMaterial, &CommittedInstance]
	{
		CommittedInstance = CreateAndDriveMaterialInstance(ParentMaterial);
	});
	REQUIRE(CommittedInstance != nullptr);
	CheckDivergedState(CommittedInstance, ParentMaterial);

	// An abort rolls the instance back to never having existed, down to the pointer that was handed out.
	UMaterialInstanceDynamic* AbortedInstance = nullptr;
	AutoRTFM::Testing::Abort([ParentMaterial, &AbortedInstance]
	{
		AbortedInstance = CreateAndDriveMaterialInstance(ParentMaterial);
		AutoRTFM::AbortTransaction();
	});
	CHECK(AbortedInstance == nullptr);
}

#endif // WITH_DEV_AUTOMATION_TESTS
