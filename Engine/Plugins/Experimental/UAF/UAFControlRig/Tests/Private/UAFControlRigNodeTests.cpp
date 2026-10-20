// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreMinimal.h"
#include "TestHarness.h"

#include "AnimationDataSource.h"
#include "Components/SkeletalMeshComponent.h"
#include "ControlRig.h"
#include "ControlRigAssetReference.h"
#include "ControlRigObjectBinding.h"
#include "Graph/UAFSystemOutputComponent.h"
#include "Misc/ScopeExit.h"
#include "UAFControlRigTestUtils.h"
#include "UAF/AnimNodeCore/UAFAnimNodeReferenceCollector.h"
#include "UAF/AnimNodeCore/UAFAnimNodeUpdate.h"
#include "UAF/AnimNodes/UAFControlRigNode.h"
#include "UAF/AnimOps/UAFControlRigAnimOp.h"
#include "UAFAssetInstance.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"

#include <catch2/catch_test_macros.hpp>

namespace UE::UAF::Tests
{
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

/**
 * Inside an anim tree the variables owner is the tree's nested asset instance, but the system output lives on the root.
 * Reading the nested instance found no mesh component, so the rig had no binding and its world transform stayed at identity.
 */
TEST_CASE("FUAFControlRig.RegistersOwnerComponentFromANestedInstance", "[UAF][UAFControlRig][unit][MustPass]")
{
	using namespace UE::UAF;

	TStrongObjectPtr<UPackage> HostObject(CreatePackage(TEXT("/Temp/UAFControlRigNodeTests_NestedInstance")));
	REQUIRE_MESSAGE("Failed to create host object", HostObject.IsValid());

	TStrongObjectPtr<USkeletalMeshComponent> MeshComponent(NewObject<USkeletalMeshComponent>(GetTransientPackage(), USkeletalMeshComponent::StaticClass(), TEXT("TestMeshComponentNestedInstance"), RF_Transient));
	REQUIRE_MESSAGE("Failed to create skeletal mesh component", MeshComponent.IsValid());

	FUAFAssetInstance RootInstance;
	Tests::FUAFControlRigNodeTests::SetSkeletalMeshComponent(RootInstance.GetOrAddComponent<FUAFSystemOutputComponent>(), MeshComponent.Get());

	// Stands in for the instance that FUAFAnimTreeNode pushes as the variables owner of its subtree
	FUAFAssetInstance NestedInstance(nullptr, &RootInstance);

	FUAFControlRigDesc Desc;
	Desc.SetControlRigReference(FControlRigAssetStrongReference(TSubclassOf<UControlRig>(UControlRig::StaticClass())));

	FUAFAnimNodeReferenceCollector GCReferences;
	FUAFAnimNodePtr Node;

	{
		FUAFAnimGraphUpdateContext Context(HostObject.Get(), &NestedInstance, GCReferences, 0.0f);
		Node = Desc.CreateInstance(Context);
	}

	// Also runs when a REQUIRE fails: releasing the last reference outside a live update context asserts
	ON_SCOPE_EXIT
	{
		FUAFAnimGraphUpdateContext Context(HostObject.Get(), &NestedInstance, GCReferences, 0.0f);
		Node = nullptr;
	};

	REQUIRE_MESSAGE("Control rig node should have been created", Node.GetReference() != nullptr);

	UControlRig* ControlRig = Tests::FindControlRigOuteredTo(HostObject.Get());
	REQUIRE_MESSAGE("Control rig instance should have been created", ControlRig != nullptr);

	UAnimationDataSourceRegistry* Registry = ControlRig->GetDataSourceRegistry();
	REQUIRE_MESSAGE("Data source registry should be valid", Registry != nullptr);

	CHECK_MESSAGE("OwnerComponent should resolve to the root's mesh component", Registry->RequestSource<USkeletalMeshComponent>(UControlRig::OwnerComponent) == MeshComponent.Get());
	CHECK_MESSAGE("The rig should be bound to the root's mesh component", ControlRig->GetObjectBinding().IsValid() && ControlRig->GetObjectBinding()->GetBoundObject() == MeshComponent.Get());
	CHECK_MESSAGE("The nested instance should not get a system output of its own", NestedInstance.TryGetComponent<FUAFSystemOutputComponent>() == nullptr);
}

/**
 * The node must survive its first update when the rig exposes nothing to bind to.
 * A rig with no public variable and no control leaves the input property bag empty, and an empty bag
 * has no struct at all. Reading the property descriptors off that null struct crashed the update.
 */
TEST_CASE("FUAFControlRig.UpdatesARigThatExposesNoBindableProperty", "[UAF][UAFControlRig][unit][MustPass]")
{
	using namespace UE::UAF;

	TStrongObjectPtr<UPackage> HostObject(CreatePackage(TEXT("/Temp/UAFControlRigNodeTests_NoBindableProperty")));
	REQUIRE_MESSAGE("Failed to create host object", HostObject.IsValid());

	TStrongObjectPtr<USkeletalMeshComponent> MeshComponent(NewObject<USkeletalMeshComponent>(GetTransientPackage(), USkeletalMeshComponent::StaticClass(), TEXT("TestMeshComponentNoBindableProperty"), RF_Transient));
	REQUIRE_MESSAGE("Failed to create skeletal mesh component", MeshComponent.IsValid());

	FUAFAssetInstance AssetInstance;
	Tests::FUAFControlRigNodeTests::SetSkeletalMeshComponent(AssetInstance.GetOrAddComponent<FUAFSystemOutputComponent>(), MeshComponent.Get());

	// A bare UControlRig declares no public variable and no control, so the descriptor caches no binding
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

		// The first update evaluates every binding once to cache the constant values. With no bindings to
		// evaluate it must do nothing rather than read an empty bag
		static_cast<FUAFControlRig*>(Node.GetReference())->PreUpdate(Context);

		CHECK_MESSAGE("The node should still hold its rig after the update", Tests::FindControlRigOuteredTo(HostObject.Get()) == ControlRig);
	}

	{
		FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);
		Node = nullptr;
	}
}

/**
 * The node has no input pin, but the AnimOp that runs the rig still consumes one pose: the rig writes its result
 * into a bundle popped off the evaluation stack. Without a child to put one there, ValidateAnimOps reports
 * "Not enough inputs for this AnimOp to consume" and the graph produces nothing.
 */
TEST_CASE("FUAFControlRig.KeepsAPoseOnTheStackForTheRigToWrite", "[UAF][UAFControlRig][unit][MustPass]")
{
	using namespace UE::UAF;

	TStrongObjectPtr<UPackage> HostObject(CreatePackage(TEXT("/Temp/UAFControlRigNodeTests_KeepsAPoseOnTheStack")));
	REQUIRE_MESSAGE("Failed to create host object", HostObject.IsValid());

	TStrongObjectPtr<USkeletalMeshComponent> MeshComponent(NewObject<USkeletalMeshComponent>(GetTransientPackage(), USkeletalMeshComponent::StaticClass(), TEXT("TestMeshComponentKeepsAPoseOnTheStack"), RF_Transient));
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
	}

	// Also runs when a REQUIRE fails: releasing the last reference outside a live update context asserts
	ON_SCOPE_EXIT
	{
		FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);
		Node = nullptr;
	};

	REQUIRE_MESSAGE("Control rig node should have been created", Node.GetReference() != nullptr);

	{
		FUAFAnimGraphUpdateContext Context(HostObject.Get(), &AssetInstance, GCReferences, 0.0f);
		const TArray<FUAFAnimOp*> AnimOps = UpdateGraph(Context, *Node);
		REQUIRE_FALSE(AnimOps.IsEmpty());
		CHECK_EQUAL(AnimOps.Last()->GetStruct(), FUAFControlRigAnimOp::StaticStruct());

		// Replays the evaluation stack. UpdateGraph reports an unbalanced graph with an ensure only, so the test
		// checks the balance itself: no AnimOp may consume a pose that is not there, and one pose must remain
		int32 NumPosesOnStack = 0;
		for (const FUAFAnimOp* AnimOp : AnimOps)
		{
			REQUIRE(NumPosesOnStack >= static_cast<int32>(AnimOp->GetNumInputs()));
			NumPosesOnStack += static_cast<int32>(AnimOp->GetNumOutputs()) - static_cast<int32>(AnimOp->GetNumInputs());
		}
		CHECK_EQUAL(NumPosesOnStack, 1);
	}
}
