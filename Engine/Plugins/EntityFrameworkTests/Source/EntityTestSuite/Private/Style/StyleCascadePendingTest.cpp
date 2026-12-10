// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

// The style component class is synthetic and passed as verse::castable_type, which only the BPVM accepts:
// the Verse VM looks every native type up among its imports.
// The Verse VM path is covered by the SceneGraphTests MTF Verse tests.
#if WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER && WITH_VERSE_BPVM

#include "Entity.h"
#include "EntityTestUtils.h"
#include "Misc/ScopeExit.h"
#include "StyleResolverTests.h"
#include "UObject/Package.h"

#include "SceneGraph.has_cascading_style.gen.h"
#include "Component.StyleNatives.gen.h"

namespace UE::SceneGraph::Style::Tests
{

/**
 * A lambda_test_component_2 that implements has_cascading_style, as a Verse component class implementing a style does.
 * Made once per process and referenced only here, so it is rooted: the collections tests run would otherwise destroy it.
 */
UClass* GetStyleComponentClass()
{
	static UClass* Class = nullptr;
	if (!Class)
	{
		UPackage* Package = GetTransientPackage();
		Class = NewObject<UClass>(Package,
			MakeUniqueObjectName(Package, UClass::StaticClass(), TEXT("SceneGraphTestPendingStyleComponent")), RF_Transient);
		Class->SetSuperStruct(verse::lambda_test_component_2::StaticClass());
		Class->Interfaces.Emplace(verse::has_cascading_style::StaticClass(), 0, false);
		Class->Bind();
		Class->StaticLink(true);
		Class->AssembleReferenceTokenStream(true);
		Class->AddToRoot();
	}
	return Class;
}

/** What ResolveEffectiveStyle finds for a class style type: the nearest object of that class in the cascade. */
const UObject* ResolveStyleClass(verse::entity& Entity, UClass* StyleClass)
{
	const TOptional<TInterfaceInstance<verse::has_cascading_style>> Found =
		verse::StyleNatives::ResolveEffectiveStyleInternal(TNonNullPtr<verse::entity>(&Entity),
			verse::castable_type(StyleClass));
	return Found.IsSet() ? Found.GetValue().GetObject().Get() : nullptr;
}

bool IsInSerializedComponents(const verse::entity& Entity, const verse::component* Component)
{
	TArray<TNonNullPtr<verse::component>> Components;
	Entity.GetComponents(Components, EEntityIterationFlags::None);
	return Components.Contains(Component);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStylePendingComponentsTest, "SceneGraph.Style.PendingComponents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FStylePendingComponentsTest::RunTest(const FString& Parameters)
{
	FEntityTestHelpers::FEntityTestContext TestContext;
	UWorld* World = TestContext.TestWorld;
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	UClass* StyleClass = GetStyleComponentClass();
	const FEntityTestHelpers::FScopedVerseCaller VerseCaller;
	UClass* const StyleTypes[] = {StyleClass, verse::has_cascading_style::StaticClass()};

	// Initialization is a lifecycle operation: components added or removed by a component's OnInitialized are pending
	// until it ends. Only initialization runs, as a synthetic class cannot be registered with a world's entity registry.

	// A component removed while the entity's lifecycle operation is pending leaves the cascade at once.
	{
		verse::entity* Entity = NewObject<verse::entity>(World);
		ON_SCOPE_EXIT
		{
			FEntityTestHelpers::RemoveTedsEntityData(Entity);
			FEntityAutomationAccess::Shutdown(Entity, World);
		};
		verse::component* Removed = NewObject<verse::component>(Entity, StyleClass);
		verse::lambda_test_component* Trigger = NewObject<verse::lambda_test_component>(Entity);
		bool bWasPending = false;
		const UObject* ResolvedAfterRemove = Removed;
		Trigger->OnInitializedFunc = [this, Entity, Removed, &bWasPending, &ResolvedAfterRemove, StyleClass, &StyleTypes,
			&VerseCaller]()
		{
			Removed->RemoveFromEntity();
			bWasPending = IsInSerializedComponents(*Entity, Removed);
			ResolvedAfterRemove = ResolveStyleClass(*Entity, StyleClass);
			TestBatchedMatchesSingleBoth(*this, TEXT("Pending removal"), *Entity, StyleTypes, VerseCaller.GetPath());
		};
		Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ Removed, Trigger }));
		TestTrue(TEXT("The style component cascades before its removal"), ResolveStyleClass(*Entity, StyleClass) == Removed);
		FEntityAutomationAccess::NotifyInitialize(Entity, World);
		TestTrue(TEXT("The removal was pending during initialization"), bWasPending);
		TestNull(TEXT("A component with a pending removal does not cascade"), ResolvedAfterRemove);
	}

	// A component added while the entity's lifecycle operation is pending cascades at once.
	{
		verse::entity* Entity = NewObject<verse::entity>(World);
		ON_SCOPE_EXIT
		{
			FEntityTestHelpers::RemoveTedsEntityData(Entity);
			FEntityAutomationAccess::Shutdown(Entity, World);
		};
		verse::lambda_test_component* Trigger = NewObject<verse::lambda_test_component>(Entity);
		verse::component* Added = nullptr;
		bool bWasPending = false;
		const UObject* ResolvedAfterAdd = nullptr;
		Trigger->OnInitializedFunc = [this, Entity, &Added, &bWasPending, &ResolvedAfterAdd, StyleClass, &StyleTypes,
			&VerseCaller]()
		{
			Added = NewObject<verse::component>(Entity, StyleClass);
			Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ Added }));
			bWasPending = !IsInSerializedComponents(*Entity, Added);
			ResolvedAfterAdd = ResolveStyleClass(*Entity, StyleClass);
			TestBatchedMatchesSingleBoth(*this, TEXT("Pending addition"), *Entity, StyleTypes, VerseCaller.GetPath());
		};
		Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ Trigger }));
		FEntityAutomationAccess::NotifyInitialize(Entity, World);
		if (TestNotNull(TEXT("The component was added during initialization"), Added))
		{
			TestTrue(TEXT("The addition was pending during initialization"), bWasPending);
			TestTrue(TEXT("A component with a pending addition cascades"), ResolvedAfterAdd == Added);
			TestTrue(TEXT("and still does once the operation is done"), ResolveStyleClass(*Entity, StyleClass) == Added);
		}
	}
	return true;
}

} // namespace UE::SceneGraph::Style::Tests

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_AUTOMATION_WORKER && WITH_VERSE_BPVM
