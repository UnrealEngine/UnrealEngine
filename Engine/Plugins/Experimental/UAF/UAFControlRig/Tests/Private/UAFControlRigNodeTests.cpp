// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "AnimationDataSource.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "ControlRigAssetReference.h"
#include "ControlRigObjectBinding.h"
#include "Graph/UAFSystemOutputComponent.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFControlRigNode.h"
#include "UAFAssetInstance.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests
{
	struct FUAFControlRigNodeTests
	{
		static void SetSkeletalMeshComponent(FUAFSystemOutputComponent& OutputComponent, USkeletalMeshComponent* MeshComponent)
		{
			OutputComponent.MeshComponent = MeshComponent;
		}
	};

	namespace
	{
		UControlRig* FindControlRigOuteredTo(UObject* HostObject)
		{
			TArray<UObject*> Inner;
			GetObjectsWithOuter(HostObject, Inner, EGetObjectsFlags::None);

			for (UObject* Object : Inner)
			{
				if (UControlRig* ControlRig = Cast<UControlRig>(Object))
				{
					return ControlRig;
				}
			}

			return nullptr;
		}
	}
}

/**
 * The node must register its bindable mesh component under UControlRig::OwnerComponent while it is being constructed.
 * UControlRig::GetOwningSceneComponent returning null is what silently makes Get Animation Attribute rig units fall back to their pin defaults.
 */
TEST_CASE("FUAFControlRig.RegistersOwnerComponentOnConstruction", "[UAF][UAFControlRig][unit][MustPass]")
{
	using namespace UE::UAF;

	TStrongObjectPtr<UPackage> HostObject(CreatePackage(TEXT("/Temp/UAFControlRigNodeTests")));
	REQUIRE_MESSAGE("Failed to create host object", HostObject.IsValid());

	TStrongObjectPtr<USkeletalMeshComponent> MeshComponent(NewObject<USkeletalMeshComponent>(GetTransientPackage(), USkeletalMeshComponent::StaticClass(), TEXT("TestMeshComponent"), RF_Transient));
	REQUIRE_MESSAGE("Failed to create skeletal mesh component", MeshComponent.IsValid());

	FUAFAssetInstance AssetInstance;
	Tests::FUAFControlRigNodeTests::SetSkeletalMeshComponent(AssetInstance.GetOrAddComponent<FUAFSystemOutputComponent>(), MeshComponent.Get());

	FUAFControlRigDesc Desc;
	Desc.SetControlRigReference(FControlRigAssetStrongReference(TSubclassOf<UControlRig>(UControlRig::StaticClass())));

	FUAFAnimNodeReferenceCollector GCReferences;
	FUAFAnimNodePtr Node;

	{
		FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);

		Node = Desc.CreateInstance(Context);
		REQUIRE_MESSAGE("Control rig node should have been created", Node.GetReference() != nullptr);

		UControlRig* ControlRig = Tests::FindControlRigOuteredTo(HostObject.Get());
		REQUIRE_MESSAGE("Control rig instance should have been created", ControlRig != nullptr);

		UAnimationDataSourceRegistry* Registry = ControlRig->GetDataSourceRegistry();
		REQUIRE_MESSAGE("Data source registry should be valid", Registry != nullptr);

		CHECK_MESSAGE("OwnerComponent should resolve to the bindable mesh component", Registry->RequestSource<USkeletalMeshComponent>(UControlRig::OwnerComponent) == MeshComponent.Get());

		CHECK_MESSAGE("The rig should be bound to the bindable mesh component", ControlRig->GetObjectBinding().IsValid() && ControlRig->GetObjectBinding()->GetBoundObject() == MeshComponent.Get());
	}

	{
		FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);
		Node = nullptr;
	}
}
