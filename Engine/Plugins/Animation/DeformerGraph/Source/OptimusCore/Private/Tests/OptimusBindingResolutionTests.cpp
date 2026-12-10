// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/MeshDeformerHost.h"
#include "ComponentSources/OptimusSceneComponentSource.h"
#include "ComponentSources/OptimusSkeletalMeshComponentSource.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/TextBuffer.h"
#include "OptimusComponentSource.h"
#include "OptimusDeformer.h"
#include "OptimusDeformerInstance.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"

namespace UE::OptimusCore::Private::Tests
{
	FString DescribeBindingObject(const UObject* InObject)
	{
		return InObject ? InObject->GetPathName() : FString(TEXT("null"));
	}

	/** Enumerates a fixed list of binding candidates for any host of the class it is registered for. */
	class FTestMeshDeformerHost : public IMeshDeformerHost
	{
	public:
		TArray<UObject*> Candidates;

		virtual ~FTestMeshDeformerHost() = default;

		void ForEachBindingCandidate(UObject* InHost, TFunctionRef<EIteration(UObject*)> InFunction) const override
		{
			for (UObject* Candidate : Candidates)
			{
				if (InFunction(Candidate) == EIteration::Break)
				{
					return;
				}
			}
		}
	};
}

/**
 * Pins how bindings resolve for an actor component host: primary binding, stored component name, resolver delegate,
 * tag search (the component that matches the fewest tags wins) and the first component of the binding class.
 * Its component API checks were first run on the code before the host decoupling, so the actor results stay exactly
 * the same; the object API (GetBindingObjects) must give the same results.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusBindingActorResolutionOrderTest, "System.Plugins.DeformerGraph.Bindings.ActorResolutionOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOptimusBindingActorResolutionOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::OptimusCore::Private::Tests;

	FTestWorldWrapper WorldWrapper;
	if (!WorldWrapper.CreateTestWorld(EWorldType::Editor))
	{
		AddError(TEXT("Failed to create the test world."));
		return false;
	}
	UWorld* World = WorldWrapper.GetTestWorld();

	const FName TagA(TEXT("BindingTestTagA"));
	const FName TagB(TEXT("BindingTestTagB"));

	// The host actor has several skeletal mesh components, so the class fallback has a choice to make.
	AActor* Actor = World->SpawnActor<AActor>();
	AActor* OtherActor = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("The test actors spawn"), Actor) || !TestNotNull(TEXT("The other test actor spawns"), OtherActor))
	{
		return false;
	}
	USkeletalMeshComponent* PrimaryMesh = NewObject<USkeletalMeshComponent>(Actor, TEXT("PrimaryMesh"));
	USkeletalMeshComponent* OneTagMesh = NewObject<USkeletalMeshComponent>(Actor, TEXT("OneTagMesh"));
	OneTagMesh->ComponentTags = {TagA};
	USkeletalMeshComponent* TwoTagMesh = NewObject<USkeletalMeshComponent>(Actor, TEXT("TwoTagMesh"));
	TwoTagMesh->ComponentTags = {TagA, TagB};
	UStaticMeshComponent* TaggedStaticMesh = NewObject<UStaticMeshComponent>(Actor, TEXT("TaggedStaticMesh"));
	TaggedStaticMesh->ComponentTags = {TagA, TagB};
	USkeletalMeshComponent* OtherActorMesh = NewObject<USkeletalMeshComponent>(OtherActor, TEXT("OtherActorMesh"));
	UStaticMeshComponent* OtherActorStaticMesh = NewObject<UStaticMeshComponent>(OtherActor, TEXT("OtherActorStaticMesh"));

	TArray<USkeletalMeshComponent*> ActorSkeletalMeshes;
	Actor->GetComponents(ActorSkeletalMeshes);
	if (!TestEqual(TEXT("The actor owns three skeletal mesh components"), ActorSkeletalMeshes.Num(), 3))
	{
		return false;
	}
	USkeletalMeshComponent* FirstSkeletalMesh = ActorSkeletalMeshes[0];
	TArray<USceneComponent*> ActorSceneComponents;
	Actor->GetComponents(ActorSceneComponents);
	USceneComponent* FirstSceneComponent = ActorSceneComponents.IsEmpty() ? nullptr : ActorSceneComponents[0];

	UOptimusDeformer* Deformer = NewObject<UOptimusDeformer>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	const UOptimusComponentSource* SkeletalSource = GetDefault<UOptimusSkeletalMeshComponentSource>();
	UOptimusComponentSourceBinding* PrimaryBinding = Deformer->AddComponentBinding(SkeletalSource, TEXT("Primary"));
	UOptimusComponentSourceBinding* StoredBinding = Deformer->AddComponentBinding(SkeletalSource, TEXT("Stored"));
	UOptimusComponentSourceBinding* ResolvedBinding = Deformer->AddComponentBinding(SkeletalSource, TEXT("Resolved"));
	UOptimusComponentSourceBinding* TaggedBinding = Deformer->AddComponentBinding(SkeletalSource, TEXT("Tagged"));
	UOptimusComponentSourceBinding* MismatchBinding = Deformer->AddComponentBinding(SkeletalSource, TEXT("Mismatch"));
	UOptimusComponentSourceBinding* SceneBinding = Deformer->AddComponentBinding(GetDefault<UOptimusSceneComponentSource>(), TEXT("Scene"));
	if (!PrimaryBinding || !StoredBinding || !ResolvedBinding || !TaggedBinding || !MismatchBinding || !SceneBinding)
	{
		AddError(TEXT("The deformer does not get its bindings"));
		return false;
	}
	if (!TestTrue(TEXT("The first binding is the primary binding"), PrimaryBinding->IsPrimaryBinding()))
	{
		return false;
	}
	TaggedBinding->ComponentTags = {TagA, TagB};
	MismatchBinding->ComponentTags = {FName(TEXT("BindingTestTagNobodyHas"))};

	enum EBinding { Primary, Stored, Resolved, Tagged, Mismatch, Scene, Num };

	UOptimusDeformerInstanceSettings* Settings = NewObject<UOptimusDeformerInstanceSettings>(GetTransientPackage(), NAME_None, RF_Transient);
	Settings->InitializeSettings(Deformer, PrimaryMesh);
	// The stored bindings are private and edited through the details panel, so the test edits them through reflection.
	const FArrayProperty* BindingsProperty = FindFProperty<FArrayProperty>(UOptimusDeformerInstanceSettings::StaticClass(), TEXT("Bindings"));
	if (!TestNotNull(TEXT("The settings have a Bindings property"), BindingsProperty))
	{
		return false;
	}
	TArray<FOptimusDeformerInstanceComponentBinding>& StoredBindings = *BindingsProperty->ContainerPtrToValuePtr<TArray<FOptimusDeformerInstanceComponentBinding>>(Settings);
	if (!TestEqual(TEXT("The settings get one entry per binding"), StoredBindings.Num(), static_cast<int32>(EBinding::Num)))
	{
		return false;
	}
	TestEqual(TEXT("The primary entry stores the primary component name"), StoredBindings[Primary].ComponentName, PrimaryMesh->GetFName());
	TestEqual(TEXT("Secondary entries store no component name"), StoredBindings[Stored].ComponentName, FName());
	StoredBindings[Stored].ComponentName = TwoTagMesh->GetFName();
	// A stored component of the wrong class is ignored, so is a component the actor does not have.
	StoredBindings[Mismatch].ComponentName = TaggedStaticMesh->GetFName();
	StoredBindings[Scene].ComponentName = FName(TEXT("NoSuchComponent"));

	// The component API and the object API give the same results for actor component hosts.
	auto CheckBindings = [this, Deformer, Settings](const TCHAR* InCase, UMeshComponent* InPrimary, const TArray<UObject*>& InExpected)
	{
		TArray<UActorComponent*> Components;
		Settings->GetComponentBindings(Deformer, InPrimary, Components);
		TArray<UObject*> Objects;
		Settings->GetBindingObjects(Deformer, InPrimary, Objects);
		if (TestEqual(FString::Printf(TEXT("%s: one component per binding"), InCase), Components.Num(), InExpected.Num())
			&& TestEqual(FString::Printf(TEXT("%s: one object per binding"), InCase), Objects.Num(), InExpected.Num()))
		{
			for (int32 Index = 0; Index < InExpected.Num(); ++Index)
			{
				TestTrue(FString::Printf(TEXT("%s: binding %d is %s (got %s)"), InCase, Index, *DescribeBindingObject(InExpected[Index]), *DescribeBindingObject(Components[Index])),
					Components[Index] == InExpected[Index]);
				TestTrue(FString::Printf(TEXT("%s: binding object %d is %s (got %s)"), InCase, Index, *DescribeBindingObject(InExpected[Index]), *DescribeBindingObject(Objects[Index])),
					Objects[Index] == InExpected[Index]);
			}
		}
	};

	// No resolver: stored name, then tags (fewest matching tags wins, other classes skipped), then the first component
	// of the binding class, which can be the primary component.
	CheckBindings(TEXT("Without resolver"), PrimaryMesh, {PrimaryMesh, TwoTagMesh, FirstSkeletalMesh, OneTagMesh, FirstSkeletalMesh, FirstSceneComponent});

	// The resolver comes after the stored name and before tags; its result is never filtered by class or actor.
	Settings->ComponentResolver.BindLambda([OtherActorStaticMesh](FName InBindingName) -> UActorComponent*
	{
		return InBindingName == TEXT("Resolved") ? OtherActorStaticMesh : nullptr;
	});
	CheckBindings(TEXT("Resolver for one binding"), PrimaryMesh, {PrimaryMesh, TwoTagMesh, OtherActorStaticMesh, OneTagMesh, FirstSkeletalMesh, FirstSceneComponent});

	Settings->ComponentResolver.BindLambda([OtherActorMesh](FName) -> UActorComponent*
	{
		return OtherActorMesh;
	});
	CheckBindings(TEXT("Resolver for every binding"), PrimaryMesh, {PrimaryMesh, TwoTagMesh, OtherActorMesh, OtherActorMesh, OtherActorMesh, OtherActorMesh});

	// Without a primary component there is no actor to search, only the resolver answers.
	CheckBindings(TEXT("No primary, resolver"), nullptr, {nullptr, OtherActorMesh, OtherActorMesh, OtherActorMesh, OtherActorMesh, OtherActorMesh});
	Settings->ComponentResolver.Unbind();
	CheckBindings(TEXT("No primary, no resolver"), nullptr, {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr});

	return true;
}

/**
 * Bindings of a host that is not an actor component: primary is the host, then the stored name among the candidates of its
 * IMeshDeformerHost implementation, then the resolvers, then the first candidate the binding's component source accepts.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOptimusBindingObjectHostResolutionOrderTest, "System.Plugins.DeformerGraph.Bindings.ObjectHostResolutionOrder",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOptimusBindingObjectHostResolutionOrderTest::RunTest(const FString& Parameters)
{
	using namespace UE::OptimusCore::Private::Tests;

	UTextBuffer* Host = NewObject<UTextBuffer>(GetTransientPackage(), NAME_None, RF_Transient);
	UTextBuffer* ResolvedObject = NewObject<UTextBuffer>(GetTransientPackage(), NAME_None, RF_Transient);
	UStaticMeshComponent* StaticMesh = NewObject<UStaticMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	USkeletalMeshComponent* FirstMesh = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	USkeletalMeshComponent* StoredMesh = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	USkeletalMeshComponent* ResolverMesh = NewObject<USkeletalMeshComponent>(GetTransientPackage(), NAME_None, RF_Transient);
	StoredMesh->ComponentTags = {TEXT("BindingTestTagA")};

	UOptimusDeformer* Deformer = NewObject<UOptimusDeformer>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	const UOptimusComponentSource* SkeletalSource = GetDefault<UOptimusSkeletalMeshComponentSource>();
	Deformer->AddComponentBinding(SkeletalSource, TEXT("Primary"));
	Deformer->AddComponentBinding(SkeletalSource, TEXT("Stored"));
	Deformer->AddComponentBinding(SkeletalSource, TEXT("Resolved"));
	UOptimusComponentSourceBinding* TaggedBinding = Deformer->AddComponentBinding(SkeletalSource, TEXT("Tagged"));
	Deformer->AddComponentBinding(GetDefault<UOptimusSceneComponentSource>(), TEXT("Scene"));
	if (!TestEqual(TEXT("The deformer gets its bindings"), Deformer->GetComponentBindings().Num(), 5) || !TestNotNull(TEXT("The tagged binding exists"), TaggedBinding))
	{
		return false;
	}
	// Tags only apply to the actor search: the tagged binding takes the first compatible candidate, not the tagged one.
	TaggedBinding->ComponentTags = {TEXT("BindingTestTagA")};

	UOptimusDeformerInstanceSettings* Settings = NewObject<UOptimusDeformerInstanceSettings>(GetTransientPackage(), NAME_None, RF_Transient);
	Settings->InitializeSettingsOnObject(Deformer, Host);
	const FArrayProperty* BindingsProperty = FindFProperty<FArrayProperty>(UOptimusDeformerInstanceSettings::StaticClass(), TEXT("Bindings"));
	if (!TestNotNull(TEXT("The settings have a Bindings property"), BindingsProperty))
	{
		return false;
	}
	TArray<FOptimusDeformerInstanceComponentBinding>& StoredBindings = *BindingsProperty->ContainerPtrToValuePtr<TArray<FOptimusDeformerInstanceComponentBinding>>(Settings);
	if (!TestEqual(TEXT("The settings get one entry per binding"), StoredBindings.Num(), 5))
	{
		return false;
	}
	TestEqual(TEXT("The primary entry stores the host name"), StoredBindings[0].ComponentName, Host->GetFName());
	StoredBindings[1].ComponentName = StoredMesh->GetFName();

	auto CheckBindings = [this, Deformer, Settings, Host](const TCHAR* InCase, const TArray<UObject*>& InExpected)
	{
		TArray<UObject*> Objects;
		Settings->GetBindingObjects(Deformer, Host, Objects);
		if (TestEqual(FString::Printf(TEXT("%s: one object per binding"), InCase), Objects.Num(), InExpected.Num()))
		{
			for (int32 Index = 0; Index < InExpected.Num(); ++Index)
			{
				TestTrue(FString::Printf(TEXT("%s: binding object %d is %s (got %s)"), InCase, Index, *DescribeBindingObject(InExpected[Index]), *DescribeBindingObject(Objects[Index])),
					Objects[Index] == InExpected[Index]);
			}
		}
	};

	// Without an IMeshDeformerHost implementation the host is the only candidate, and it is no skeletal mesh.
	CheckBindings(TEXT("No candidates"), {Host, nullptr, nullptr, nullptr, nullptr});

	FTestMeshDeformerHost TestHost;
	TestHost.Candidates = {StaticMesh, FirstMesh, StoredMesh, Host};
	const FComponentInterfaceImplementerHandle Handle = IMeshDeformerHost::AddImplementer({UTextBuffer::StaticClass(), [&TestHost](UObject*) -> IMeshDeformerHost*
	{
		return &TestHost;
	}});
	ON_SCOPE_EXIT
	{
		IMeshDeformerHost::RemoveImplementer(Handle);
	};

	CheckBindings(TEXT("Candidates"), {Host, StoredMesh, FirstMesh, FirstMesh, StaticMesh});

	Settings->BindingObjectResolver.BindLambda([ResolvedObject](FName InBindingName) -> UObject*
	{
		return InBindingName == TEXT("Resolved") ? ResolvedObject : nullptr;
	});
	CheckBindings(TEXT("Object resolver"), {Host, StoredMesh, ResolvedObject, FirstMesh, StaticMesh});

	// The component resolver is asked first; stored names still come before both resolvers.
	Settings->ComponentResolver.BindLambda([ResolverMesh](FName) -> UActorComponent*
	{
		return ResolverMesh;
	});
	CheckBindings(TEXT("Both resolvers"), {Host, StoredMesh, ResolverMesh, ResolverMesh, ResolverMesh});

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
