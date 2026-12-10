// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "ObjectTools.h"
#include "PrefabTestComponents.h"
#include "SceneGraphUtil.h"
#include "Verse/VersePathRegistry.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#define LOCTEXT_NAMESPACE "VerseSubobjectPrefabAccessTests"

/**
 * Tests for UBaseVerseSubobject::VerseAccessibility authored on an entity/component through the editor.
 */
namespace FVerseSubobjectPrefabAccessTests
{
	static void MakeGloballyUniqueTestAssetPathName(const FString& Path, FString& PackageName, FString& Name)
	{
		// Short GUIDs can contain a dash, which prefab names reject, so use hex digits.
		Name = Name + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		PackageName = Path / Name;
	}

	BEGIN_DEFINE_SPEC(FVerseSubobjectPrefabAccessTestFixture, "SceneGraph.VerseSubobjectPrefabAccess",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

		TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext = nullptr;
		UWorld* World = nullptr;
		TArray<UObject*> Assets;

		static constexpr const TCHAR* GrantedModulePath = TEXT("/verse.org/VerseSubobjectPrefabAccessTest/Granted");
		static constexpr const TCHAR* DeniedModulePath = TEXT("/verse.org/VerseSubobjectPrefabAccessTest/Denied");
		
		const FName RegistryPackageName = FName(TEXT("VerseSubobjectPrefabAccessTestPackage"));
		UE::Core::FWeakVersePath GrantedCallerPath;
		UE::Core::FWeakVersePath DeniedCallerPath;

		void RegisterScopes()
		{
			using namespace UE::VersePathRegistry;
			using namespace UE::Core;

			FRegistryBuilder RegistryBuilder(RegistryPackageName);
			RegistryBuilder.RegisterPath({ .Path = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
			RegistryBuilder.RegisterPath({ .Path = FStrongVersePath(TEXT("/verse.org/VerseSubobjectPrefabAccessTest")), .Parent = FStrongVersePath(TEXT("/verse.org")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Public });
			
			RegistryBuilder.RegisterPath({ .Path = FStrongVersePath(GrantedModulePath), .Parent = FStrongVersePath(TEXT("/verse.org/VerseSubobjectPrefabAccessTest")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });
			RegistryBuilder.RegisterPath({ .Path = FStrongVersePath(DeniedModulePath), .Parent = FStrongVersePath(TEXT("/verse.org/VerseSubobjectPrefabAccessTest")), .Kind = EPathKind::Module, .ReadAccess = EVerseAccessLevel::Internal });

			FVersePathRegistry::Get().RegisterPackagePaths(RegistryBuilder);

			GrantedCallerPath = FStrongVersePath(GrantedModulePath).ToWeak();
			DeniedCallerPath = FStrongVersePath(DeniedModulePath).ToWeak();
		}

		void UnregisterScopes()
		{
			UE::VersePathRegistry::FVersePathRegistry::Get().UnregisterPackagePaths(RegistryPackageName);
		}

		void CreateEntity(verse::entity*& OutEntity, const FName& Name, verse::entity* Parent = nullptr)
		{
			OutEntity = nullptr;
			verse::entity* NewEntity = UE::SceneGraphUtil::CreateEntity(UE::SceneGraphUtil::FCreateEntityParams(World).SetEntityName(Name).SetParentEntity(Parent));
			ENTITY_TEST_NOT_NULL(TEXT("Expecting entity to be valid."), NewEntity);
			OutEntity = NewEntity;
		}

	END_DEFINE_SPEC(FVerseSubobjectPrefabAccessTestFixture)

	void FVerseSubobjectPrefabAccessTestFixture::Define()
	{
		BeforeEach([this]()
		{
			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor);
			World = TestContext->TestWorld;
			RegisterScopes();
		});

		AfterEach([this]()
		{
			UnregisterScopes();
			TestContext.Reset();

			ObjectTools::ForceDeleteObjects(Assets, false);
			Assets.Empty();
		});

		It("Editor-authored Scoped VerseAccessibility resolves against the runtime registry", [this]()
		{
			verse::entity* Root;
			CreateEntity(Root, FName("ScopedRoot"));
			if (!Root)
			{
				return;
			}

			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(Root, FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { GrantedModulePath }));

			ENTITY_TEST_TRUE(TEXT("Expecting a caller inside the authored scope to be granted access."), Root->IsDirectlyAccessible(GrantedCallerPath));
			ENTITY_TEST_FALSE(TEXT("Expecting a caller outside the authored scope to be denied access."), Root->IsDirectlyAccessible(DeniedCallerPath));
		});

		It("Editor-authored Scoped VerseAccessibility survives prefab instancing", [this]()
		{
			verse::entity* Root;
			CreateEntity(Root, FName("ScopedRoot"));
			if (!Root)
			{
				return;
			}

			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(Root, FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { GrantedModulePath }));

			FString PackageName;
			FString Name = TEXT("VerseSubobjectPrefabAccessTest");
			MakeGloballyUniqueTestAssetPathName(TEXT("/Game"), PackageName, Name);

			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(Name, PackageName);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting prefab to be valid."), Prefab);
			if (!Prefab)
			{
				return;
			}
			Assets.Add(Prefab);

			// CreatePrefabFromEntity instances Root as the archetype of a new object - this is what
			// actually exercises whether RuntimeVerseAccess (and the PostDuplicate/PostLoad rebuild it
			// relies on) survives instancing, rather than just the original edit on Root itself.
			verse::entity* Instance = UE::SceneGraphUtil::CreatePrefabFromEntity(Root, Prefab);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to be valid."), Instance);
			if (!Instance)
			{
				return;
			}

			ENTITY_TEST_TRUE(TEXT("Expecting the prefab instance to grant access to a caller inside the authored scope."), Instance->IsDirectlyAccessible(GrantedCallerPath));
			ENTITY_TEST_FALSE(TEXT("Expecting the prefab instance to deny a caller outside the authored scope."), Instance->IsDirectlyAccessible(DeniedCallerPath));
		});

		It("Editor-authored Scoped VerseAccessibility on a component resolves against the runtime registry", [this]()
		{
			verse::entity* Root;
			CreateEntity(Root, FName("ScopedComponentRoot"));
			if (!Root)
			{
				return;
			}

			verse::prefab_test_component* Component = UE::SceneGraphAPI::CreateComponent<verse::prefab_test_component>(Root);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting component to be valid."), Component);
			if (!Component)
			{
				return;
			}

			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(Component, FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { GrantedModulePath }));

			ENTITY_TEST_TRUE(TEXT("Expecting a caller inside the authored scope to be granted access."), Component->IsDirectlyAccessible(GrantedCallerPath));
			ENTITY_TEST_FALSE(TEXT("Expecting a caller outside the authored scope to be denied access."), Component->IsDirectlyAccessible(DeniedCallerPath));
		});

		It("Editor-authored Scoped VerseAccessibility on a component survives prefab instancing", [this]()
		{
			verse::entity* Root;
			CreateEntity(Root, FName("ScopedComponentRoot"));
			if (!Root)
			{
				return;
			}

			verse::prefab_test_component* Component = UE::SceneGraphAPI::CreateComponent<verse::prefab_test_component>(Root);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting component to be valid."), Component);
			if (!Component)
			{
				return;
			}

			UE::SceneGraphAPI::EditOwningFieldAccessSpecifier(Component, FVerseAccessSpecifier(EVerseAccessLevel::Scoped, { GrantedModulePath }));

			FString PackageName;
			FString Name = TEXT("VerseSubobjectPrefabAccessComponentTest");
			MakeGloballyUniqueTestAssetPathName(TEXT("/Game"), PackageName, Name);

			UEntityPrefab* Prefab = UE::SceneGraphUtil::CreateEmptyPrefab(Name, PackageName);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting prefab to be valid."), Prefab);
			if (!Prefab)
			{
				return;
			}
			Assets.Add(Prefab);

			verse::entity* Instance = UE::SceneGraphUtil::CreatePrefabFromEntity(Root, Prefab);
			ENTITY_TEST_NOT_NULL(TEXT("Expecting instance to be valid."), Instance);
			if (!Instance)
			{
				return;
			}
			
			verse::prefab_test_component* InstanceComponent = Instance->GetComponentByType<verse::prefab_test_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Expecting instance component to be valid."), InstanceComponent);
			if (!InstanceComponent)
			{
				return;
			}

			ENTITY_TEST_TRUE(TEXT("Expecting the prefab instance's component to grant access to a caller inside the authored scope."), InstanceComponent->IsDirectlyAccessible(GrantedCallerPath));
			ENTITY_TEST_FALSE(TEXT("Expecting the prefab instance's component to deny a caller outside the authored scope."), InstanceComponent->IsDirectlyAccessible(DeniedCallerPath));
		});
	}
}

#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER
