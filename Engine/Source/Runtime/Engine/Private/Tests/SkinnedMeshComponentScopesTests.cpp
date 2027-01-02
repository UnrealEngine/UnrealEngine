// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkinnedMeshComponentScopes.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/ComponentInterfaces.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAssetExtension.h"
#include "Engine/World.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SkinnedAssetCompiler.h"
#include "Tests/AutomationCommon.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::SkinnedMesh::ComponentScopesTests
{
namespace
{
	/** A world with two components that use one mesh and a third that uses another mesh, which the scopes must leave alone. */
	struct FScopesTestScene
	{
		FTestWorldWrapper WorldWrapper;
		USkeletalMesh* Mesh = nullptr;
		USkeletalMesh* OtherMesh = nullptr;
		USkeletalMeshComponent* First = nullptr;
		USkeletalMeshComponent* Second = nullptr;
		USkeletalMeshComponent* Other = nullptr;

		~FScopesTestScene()
		{
			// The world owns the components directly, without an actor, so destroying the world doesn't unregister them.
			for (USkeletalMeshComponent* Component : { First, Second, Other })
			{
				if (Component)
				{
					Component->DestroyComponent();
				}
			}
		}

		/** With bCopyMesh the mesh is a copy of the asset, for a test that rebuilds it. */
		bool Create(FAutomationTestBase& Test, bool bCopyMesh = false)
		{
			Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
			if (Mesh && bCopyMesh)
			{
				MeshCopy.Reset(DuplicateObject<USkeletalMesh>(Mesh, GetTransientPackage()));
				Mesh = MeshCopy.Get();
				FSkinnedAssetCompilingManager::Get().FinishCompilation({ Mesh });
				// The copy has the flags of the asset, and the editor never collects standalone objects.
				Mesh->ClearFlags(RF_Standalone);
			}
			OtherMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EditorMeshes/SkeletalMesh/DefaultSkeletalMesh.DefaultSkeletalMesh"));
			if (!Test.TestNotNull(TEXT("The mesh loads"), Mesh) || !Test.TestNotNull(TEXT("The other mesh loads"), OtherMesh)
				|| !Test.TestTrue(TEXT("The test world is created"), WorldWrapper.CreateTestWorld(EWorldType::EditorPreview)))
			{
				return false;
			}

			First = AddComponent(*Mesh);
			Second = AddComponent(*Mesh);
			Other = AddComponent(*OtherMesh);
			return Test.TestTrue(TEXT("The components start with render state"), First->IsRenderStateCreated() && Second->IsRenderStateCreated() && Other->IsRenderStateCreated());
		}

		void TestRestored(FAutomationTestBase& Test, const TCHAR* ScopeName) const
		{
			for (const USkeletalMeshComponent* Component : { First, Second, Other })
			{
				Test.TestTrue(FString::Printf(TEXT("%s: every component is registered afterwards"), ScopeName), Component->IsRegistered());
				Test.TestTrue(FString::Printf(TEXT("%s: every component has render state afterwards"), ScopeName), Component->IsRenderStateCreated());
			}
		}

	private:
		TStrongObjectPtr<USkeletalMesh> MeshCopy;

		USkeletalMeshComponent* AddComponent(USkeletalMesh& InMesh) const
		{
			UWorld* World = WorldWrapper.GetTestWorld();
			USkeletalMeshComponent* Component = NewObject<USkeletalMeshComponent>(World, NAME_None, RF_Transient);
			Component->SetSkeletalMeshAsset(&InMesh);
			Component->RegisterComponentWithWorld(World);
			return Component;
		}
	};

	bool CanRunScopesTest(FAutomationTestBase& Test)
	{
		if (!FApp::CanEverRender())
		{
			Test.AddInfo(TEXT("Skipped: this process doesn't render, so components have no render state."));
			return false;
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinnedMeshRecreateRenderStateScopeTest,
	"System.Engine.SkinnedMesh.ComponentScopes.RecreateRenderState",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkinnedMeshRecreateRenderStateScopeTest::RunTest(const FString& Parameters)
{
	if (!CanRunScopesTest(*this))
	{
		return true;
	}

	FScopesTestScene Scene;
	if (!Scene.Create(*this))
	{
		return false;
	}

	int32 NumMeshComponents = 0;
	{
		const FSkinnedMeshComponentRecreateRenderStateContext Scope(Scene.Mesh);
		NumMeshComponents = Scope.NumComponents();
		TestTrue(TEXT("One mesh: both of its components are gathered"), NumMeshComponents >= 2);
		TestFalse(TEXT("One mesh: the first component has no render state in the scope"), Scene.First->IsRenderStateCreated());
		TestFalse(TEXT("One mesh: the second component has no render state in the scope"), Scene.Second->IsRenderStateCreated());
		TestTrue(TEXT("One mesh: the components stay registered"), Scene.First->IsRegistered() && Scene.Second->IsRegistered());
		TestTrue(TEXT("One mesh: the component of the other mesh keeps its render state"), Scene.Other->IsRenderStateCreated());
	}
	Scene.TestRestored(*this, TEXT("One mesh"));

	{
		USkinnedAsset* Meshes[] = { Scene.Mesh, Scene.OtherMesh };
		const FSkinnedMeshComponentRecreateRenderStateContext Scope(Meshes);
		TestTrue(TEXT("Two meshes: the component of the other mesh is gathered too"), Scope.NumComponents() > NumMeshComponents);
		TestFalse(TEXT("Two meshes: the component of the first mesh has no render state in the scope"), Scene.First->IsRenderStateCreated());
		TestFalse(TEXT("Two meshes: the component of the other mesh has no render state in the scope"), Scene.Other->IsRenderStateCreated());
	}
	Scene.TestRestored(*this, TEXT("Two meshes"));

	{
		const FSkinnedMeshComponentRecreateRenderStateContext Scope(nullptr);
		TestFalse(TEXT("No mesh: the component of the first mesh has no render state in the scope"), Scene.First->IsRenderStateCreated());
		TestFalse(TEXT("No mesh: the component of the other mesh has no render state in the scope"), Scene.Other->IsRenderStateCreated());
	}
	Scene.TestRestored(*this, TEXT("No mesh"));

	return true;
}

/** The scope that a mesh is built in is known only by its interface, and recreates the render state at its end. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinnedMeshBuildScopeTest,
	"System.Engine.SkinnedMesh.ComponentScopes.Build",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkinnedMeshBuildScopeTest::RunTest(const FString& Parameters)
{
	if (!CanRunScopesTest(*this))
	{
		return true;
	}

	// Components elsewhere may use the asset itself
	FScopesTestScene Scene;
	if (!Scene.Create(*this, /*bCopyMesh*/ true))
	{
		return false;
	}

	{
		const TUniquePtr<ISkinnedAssetBuildScope> Scope = Scene.Mesh->GetPartial<FSkinnedAssetExtension>().BeginBuild();
		TestTrue(TEXT("Build: a mesh has a scope"), Scope.IsValid());
		TestFalse(TEXT("Build: the first component has no render state in the scope"), Scene.First->IsRenderStateCreated());
		TestFalse(TEXT("Build: the second component has no render state in the scope"), Scene.Second->IsRenderStateCreated());
		TestTrue(TEXT("Build: the component of the other mesh keeps its render state"), Scene.Other->IsRenderStateCreated());
	}
	Scene.TestRestored(*this, TEXT("Build"));
	if (!Scene.First->IsRenderStateCreated())
	{
		return false;
	}

	// Registering a component again creates the render state that it lost
	Scene.First->GetPrimitiveComponentInterface()->DestroyRenderState();
	TestFalse(TEXT("ReregisterComponents: the first component has no render state before"), Scene.First->IsRenderStateCreated());
	Scene.Mesh->GetPartial<FSkinnedAssetExtension>().ReregisterComponents();
	Scene.TestRestored(*this, TEXT("ReregisterComponents"));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshReregisterScopeTest,
	"System.Engine.SkinnedMesh.ComponentScopes.Reregister",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshReregisterScopeTest::RunTest(const FString& Parameters)
{
	if (!CanRunScopesTest(*this))
	{
		return true;
	}

	FScopesTestScene Scene;
	if (!Scene.Create(*this))
	{
		return false;
	}

	{
		const FScopedSkeletalMeshReregisterContexts Scope(Scene.Mesh);
		TestFalse(TEXT("The first component is unregistered in the scope"), Scene.First->IsRegistered());
		TestFalse(TEXT("The second component is unregistered in the scope"), Scene.Second->IsRegistered());
		TestTrue(TEXT("The component of the other mesh stays registered"), Scene.Other->IsRegistered());
	}
	Scene.TestRestored(*this, TEXT("Reregister"));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshPostEditChangeScopeTest,
	"System.Engine.SkinnedMesh.ComponentScopes.PostEditChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshPostEditChangeScopeTest::RunTest(const FString& Parameters)
{
	if (!CanRunScopesTest(*this))
	{
		return true;
	}

	FScopesTestScene Scene;
	if (!Scene.Create(*this))
	{
		return false;
	}

	// The mesh isn't changed, so it doesn't need a PostEditChange that rebuilds it.
	constexpr bool bCallPostEditChange = false;
	{
		constexpr bool bReregisterComponents = true;
		FScopedSkeletalMeshPostEditChange Scope(nullptr, bCallPostEditChange, bReregisterComponents);
		TestTrue(TEXT("The components stay registered while the scope has no mesh"), Scene.First->IsRegistered());

		Scope.SetSkeletalMesh(Scene.Mesh);
		TestFalse(TEXT("The first component is unregistered in the scope"), Scene.First->IsRegistered());
		TestFalse(TEXT("The second component is unregistered in the scope"), Scene.Second->IsRegistered());
		TestTrue(TEXT("The component of the other mesh stays registered"), Scene.Other->IsRegistered());

		{
			const FScopedSkeletalMeshPostEditChange InnerScope(Scene.Mesh, bCallPostEditChange, bReregisterComponents);
		}
		TestFalse(TEXT("The end of an inner scope doesn't register the components"), Scene.First->IsRegistered());
	}
	Scene.TestRestored(*this, TEXT("PostEditChange"));

	{
		constexpr bool bReregisterComponents = false;
		const FScopedSkeletalMeshPostEditChange Scope(Scene.Mesh, bCallPostEditChange, bReregisterComponents);
		TestTrue(TEXT("The components stay registered when the scope doesn't reregister them"), Scene.First->IsRegistered() && Scene.First->IsRenderStateCreated());
	}
	Scene.TestRestored(*this, TEXT("PostEditChange without reregistering"));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkeletalMeshPostEditChangeScopeRebuildTest,
	"System.Engine.SkinnedMesh.ComponentScopes.PostEditChangeRebuildsOnce",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSkeletalMeshPostEditChangeScopeRebuildTest::RunTest(const FString& Parameters)
{
	if (!CanRunScopesTest(*this))
	{
		return true;
	}

	FScopesTestScene Scene;
	if (!Scene.Create(*this, /*bCopyMesh*/ true))
	{
		return false;
	}

	int32 NumPreChanges = 0;
	int32 NumPostEditChanges = 0;
	bool bRegisteredDuringPostEditChange = false;
	const FDelegateHandle PreChangeHandle = Scene.Mesh->GetOnPreMeshChange().AddLambda([&NumPreChanges]() { ++NumPreChanges; });
	// Only PostEditChange calls this one. OnObjectPropertyChanged is also called when the compile finishes.
	const FDelegateHandle ChangedHandle = Scene.Mesh->GetOnMeshChanged().AddLambda([&]()
	{
		++NumPostEditChanges;
		bRegisteredDuringPostEditChange |= Scene.First->IsRegistered() || Scene.Second->IsRegistered();
	});
	ON_SCOPE_EXIT
	{
		Scene.Mesh->GetOnPreMeshChange().Remove(PreChangeHandle);
		Scene.Mesh->GetOnMeshChanged().Remove(ChangedHandle);
	};

	{
		const FScopedSkeletalMeshPostEditChange Scope(Scene.Mesh);
		TestEqual(TEXT("The outer scope announces the change"), NumPreChanges, 1);
		TestFalse(TEXT("The component is unregistered in the scope"), Scene.First->IsRegistered());
		{
			const FScopedSkeletalMeshPostEditChange InnerScope(Scene.Mesh);
		}
		TestEqual(TEXT("An inner scope doesn't announce it again"), NumPreChanges, 1);
		TestEqual(TEXT("The end of an inner scope doesn't rebuild the mesh"), NumPostEditChanges, 0);
		TestFalse(TEXT("The component is still unregistered after the inner scope"), Scene.First->IsRegistered());
	}
	TestEqual(TEXT("The end of the outer scope rebuilds the mesh once"), NumPostEditChanges, 1);
	TestFalse(TEXT("No component is registered while the mesh is rebuilt"), bRegisteredDuringPostEditChange);
	TestFalse(TEXT("The mesh is compiled when the scope ends"), Scene.Mesh->IsCompiling());
	Scene.TestRestored(*this, TEXT("PostEditChange with a rebuild"));

	return true;
}

} // namespace UE::SkinnedMesh::ComponentScopesTests

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
