// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/Array.h"
#include "MaterialDomain.h"
#include "Materials/MaterialBuildData.h"
#include "Materials/MaterialInstanceConstantBuildData.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialEditorOnlyData.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialInstanceBuildData.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialParameters.h"
#include "Materials/MaterialRenderProxy.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "RenderingThread.h"
#include "UObject/GarbageCollection.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace MaterialInstanceRenderProxyTests
{
	static const FName TestSwitchName("TestSwitch");

	struct FTestMaterial
	{
		TStrongObjectPtr<UMaterial> Material;
		UMaterialExpressionStaticSwitchParameter* Switch = nullptr;
	};

	template<typename ExpressionType>
	static ExpressionType* AddExpression(UMaterial& Material)
	{
		ExpressionType* Expression = NewObject<ExpressionType>(&Material);
		Material.GetPartial<FMaterialBuildData>().GetExpressionCollection().AddExpression(Expression);
		Expression->Material = &Material;
		return Expression;
	}

	/** Builds EmissiveColor = TestSwitch ? Red : Green on a transient post-process material, a domain with few shaders to compile. */
	static FTestMaterial CreateTestMaterial()
	{
		FTestMaterial Result;
		Result.Material.Reset(NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient));
		UMaterial& Material = *Result.Material;
		Material.MaterialDomain = MD_PostProcess;

		UMaterialExpressionConstant3Vector* Red = AddExpression<UMaterialExpressionConstant3Vector>(Material);
		Red->Constant = FLinearColor::Red;
		UMaterialExpressionConstant3Vector* Green = AddExpression<UMaterialExpressionConstant3Vector>(Material);
		Green->Constant = FLinearColor::Green;

		UMaterialExpressionStaticSwitchParameter* Switch = AddExpression<UMaterialExpressionStaticSwitchParameter>(Material);
		Switch->ParameterName = TestSwitchName;
		Switch->UpdateParameterGuid(true, false);
		Switch->A.Connect(0, Red);
		Switch->B.Connect(0, Green);

		Material.GetEditorOnlyData()->EmissiveColor.Connect(0, Switch);
		Material.PostEditChange();

		Result.Switch = Switch;
		return Result;
	}

	/** Returns the material the render thread resolves for Proxy, the one its uniform expressions are evaluated against. */
	static const FMaterial* GetRenderThreadMaterial(const FMaterialRenderProxy& Proxy)
	{
		const FMaterial* Material = nullptr;
		ENQUEUE_RENDER_COMMAND(MaterialInstanceRenderProxyTestsGetMaterial)(
			[&Proxy, &Material](FRHICommandListImmediate&)
			{
				Material = Proxy.GetMaterialNoFallback(GMaxRHIFeatureLevel);
			});
		FlushRenderingCommands();
		return Material;
	}
}

// Incremental garbage collection can run BeginDestroy on a parent instance while a child instance it reaches later still renders. Until the
// parent's FinishDestroy the child must keep resolving the parent's static permutation: resolving past the parent picks another material, whose
// uniform buffer layout no longer matches the buffer the child re-evaluates its uniform expressions into.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMaterialInstanceRenderProxyReleasedParentTest,
	"System.Engine.Materials.MaterialInstanceRenderProxy.ChildKeepsReleasedParentPermutation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMaterialInstanceRenderProxyReleasedParentTest::RunTest(const FString& Parameters)
{
	using namespace MaterialInstanceRenderProxyTests;

	if (!FApp::CanEverRender())
	{
		AddInfo(TEXT("Skipped: this process cannot render, so material instances have no render proxies."));
		return true;
	}

	FTestMaterial TestMaterial = CreateTestMaterial();

	// Garbage collection routes BeginDestroy in object index order: the lowest index plays the parent and the next one the child. The highest keeps
	// the child from being the last object unhashed, since FinishDestroy only starts after that and the test reads both instances until then.
	TArray<TStrongObjectPtr<UMaterialInstanceConstant>> Instances;
	for (int32 Index = 0; Index < 3; ++Index)
	{
		Instances.Emplace(NewObject<UMaterialInstanceConstant>(GetTransientPackage(), NAME_None, RF_Transient));
	}
	Instances.Sort([](const TStrongObjectPtr<UMaterialInstanceConstant>& A, const TStrongObjectPtr<UMaterialInstanceConstant>& B)
		{
			return A->GetUniqueID() < B->GetUniqueID();
		});
	UMaterialInstanceConstant* Parent = Instances[0].Get();
	UMaterialInstanceConstant* Child = Instances[1].Get();

	ON_SCOPE_EXIT
	{
		for (TStrongObjectPtr<UMaterialInstanceConstant>& Instance : Instances)
		{
			Instance->MarkAsGarbage();
		}
		Instances.Empty();
		TestMaterial.Material.Reset();
		// Also completes the incremental purge below when a check bailed out of it.
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	};

	Parent->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(TestMaterial.Material.Get(), false);
	{
		FMaterialParameterMetadata SwitchValue;
		SwitchValue.Value = true;
		SwitchValue.ExpressionGuid = TestMaterial.Switch->ExpressionGUID;

		FMaterialInstanceParameterUpdateContext UpdateContext(Parent);
		UpdateContext.SetParameterValueEditorOnly(FMaterialParameterInfo(TestSwitchName), SwitchValue);
	}
	Child->GetPartial<FMaterialInstanceConstantBuildData>().SetParentEditorOnly(Parent, false);

	UTEST_TRUE(TEXT("The parent has its own static permutation"), Parent->bHasStaticPermutationResource);
	UTEST_FALSE(TEXT("The child has no static permutation of its own"), Child->bHasStaticPermutationResource);

	FMaterialResource* ParentPermutation = Parent->GetMaterialResource(GMaxRHIShaderPlatform);
	UTEST_NOT_NULL(TEXT("The parent's static permutation has a resource for the max shader platform"), ParentPermutation);
	ParentPermutation->FinishCompilation();
	FlushRenderingCommands();

	// Game-side, GetRenderProxy returns the instance's own proxy when it has one rather than a fallback up the parent chain.
	UTEST_NOT_NULL(TEXT("The child has its own render proxy"), Child->GetInstanceRenderProxy());
	const FMaterialRenderProxy* ChildProxy = Child->GetRenderProxy();
	UTEST_TRUE(TEXT("The child resolves its parent's static permutation"), GetRenderThreadMaterial(*ChildProxy) == ParentPermutation);

	// Start from a completed purge, so the incremental one below only has to unhash this test's instances.
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	for (TStrongObjectPtr<UMaterialInstanceConstant>& Instance : Instances)
	{
		Instance->MarkAsGarbage();
	}
	Instances.Empty();

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, /*bPerformFullPurge*/ false);
	if (Parent->HasAnyFlags(RF_BeginDestroyed))
	{
		AddInfo(TEXT("Skipped: gc.IncrementalBeginDestroyEnabled is 0, so no frame renders between two BeginDestroy calls."));
		return true;
	}

	// Without a time limit left, each step routes a single BeginDestroy, like a frame that runs out of its garbage collection budget.
	const FMaterial* ChildMaterialWhileParentReleased = nullptr;
	bool bParentReleasedBeforeChild = false;
	while (IsIncrementalUnhashPending() && !Child->HasAnyFlags(RF_BeginDestroyed))
	{
		IncrementalPurgeGarbage(/*bUseTimeLimit*/ true, /*TimeLimit*/ 0.0);
		if (!bParentReleasedBeforeChild && Parent->HasAnyFlags(RF_BeginDestroyed) && !Child->HasAnyFlags(RF_BeginDestroyed))
		{
			bParentReleasedBeforeChild = true;
			ChildMaterialWhileParentReleased = GetRenderThreadMaterial(*ChildProxy);
		}
	}

	UTEST_TRUE(TEXT("Garbage collection ran BeginDestroy on the parent before the child"), bParentReleasedBeforeChild);
	UTEST_TRUE(TEXT("After the parent's BeginDestroy the child still resolves its parent's static permutation"), ChildMaterialWhileParentReleased == ParentPermutation);

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
