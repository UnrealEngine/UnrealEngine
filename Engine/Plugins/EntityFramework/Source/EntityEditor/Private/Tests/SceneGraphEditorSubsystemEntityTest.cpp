// Copyright Epic Games, Inc. All Rights Reserved.

#include "Component.h"  // verse::component::StaticClass() for the class-discovery specs
#include "Containers/UnrealString.h"
#include "Editor.h"  // GEditor: the editor world the scratch entities live in
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"  // verse::entity::StaticClass() for the lifecycle round-trip
#include "EntityPrefab.h"  // UEntityPrefab, for the prefab-template fixture
#include "LevelEntity.h"  // verse::level_entity + ALevelEntity for the root-entity specs
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "SceneGraph/SceneGraphEditorSubsystem.h"
#include "SceneGraphUtil.h"  // a nested root for the root specs; CreateEmptyPrefab for the template fixture
#include "SimulationEntity.h"  // verse::simulation_entity: the nested-root fixture
#include "TagComponent.h"  // verse::tag_component: an @hide_in_editor component AddComponent must refuse
#include "Templates/UniquePtr.h"
#include "Tests/SceneGraphEditorSubsystemTestUtils.h"
#include "UObject/Package.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(
	FSceneGraphEditorSubsystemEntitySpec,
	TEXT("SceneGraph.Entity.EditorSubsystem"),
	UE::SceneGraphEditorSubsystem::Tests::TestFlags)

	void ExpectNoException()
	{
		check(RaisedErrors.IsValid());
		TestEqual(TEXT("Error"), *RaisedErrors->GetErrors(), TEXT(""));
		// Recreate (not Reset/destroy) so multi-cycle tests can keep capturing.
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
	}

	void ExpectExceptionContains(const FString& ErrorMessage)
	{
		check(RaisedErrors.IsValid());
		TestTrue(*FString::Printf(TEXT("Error contains '%s'"), *ErrorMessage),
			RaisedErrors->GetErrors().Contains(ErrorMessage));
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
	}

	// Creates a scratch entity (a transform component is auto-added) and returns it, null on failure.
	// The caller asserts via ExpectNoException and cleans up with DeleteScratchEntity.
	UBaseEntity* CreateScratchEntity()
	{
		check(RaisedErrors.IsValid());
		FEntityInfo Created;
		RaisedErrors->CaptureErrorsIn([this, &Created]()
		{
			Created = Subsystem->CreateEntity(
				verse::entity::StaticClass(), FTransform::Identity, TEXT("ToolsetPropTest"));
		});
		return Created.Entity;
	}

	void DeleteScratchEntity(UBaseEntity* Entity)
	{
		check(RaisedErrors.IsValid());
		if (!Entity)
		{
			return;
		}
		RaisedErrors->CaptureErrorsIn([this, Entity]() { Subsystem->DeleteEntity(Entity); });
	}

	ULevel* GetEditorPersistentLevel()
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		return World ? World->PersistentLevel : nullptr;
	}

	// Creates an empty Verse prefab asset and returns its template root entity, the generated class's
	// default object that the prefab's contents hang off. Null if the asset could not be created. The
	// caller cleans up with DeleteScratchPrefab.
	UBaseEntity* CreateScratchPrefab(UEntityPrefab*& OutPrefab)
	{
		// FKismetEditorUtilities::CreateBlueprint asserts (fatally) on a name already present in the
		// package, so give every run its own asset.
		const FString AssetName = FString::Printf(
			TEXT("SceneGraphEditorSubsystemSpecPrefab_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));
		OutPrefab = UE::SceneGraphUtil::CreateEmptyPrefab(
			AssetName, FString::Printf(TEXT("/Temp/SceneGraphEditorSubsystemSpec/%s"), *AssetName));
		return OutPrefab && OutPrefab->GeneratedClass
			? Cast<UBaseEntity>(OutPrefab->GeneratedClass->GetDefaultObject())
			: nullptr;
	}

	void DeleteScratchPrefab(UEntityPrefab* Prefab)
	{
		if (!Prefab)
		{
			return;
		}
		// The asset was never saved: drop the references that keep it alive and the package's dirty
		// flag, so it can be collected and can't prompt a save in an interactive editor run.
		Prefab->ClearFlags(RF_Public | RF_Standalone);
		Prefab->GetPackage()->SetDirtyFlag(false);
	}

private:
	TUniquePtr<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors> RaisedErrors;
	USceneGraphEditorSubsystem* Subsystem = nullptr;

END_DEFINE_SPEC(FSceneGraphEditorSubsystemEntitySpec)

void FSceneGraphEditorSubsystemEntitySpec::Define()
{
	BeforeEach([this]()
	{
		Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
		check(Subsystem);
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
	});

	AfterEach([this]()
	{
		if (RaisedErrors.IsValid())
		{
			ExpectNoException();
		}
	});

	Describe(TEXT("FindEntities"), [this]()
	{
		It(TEXT("Returns without error on a level with no Scene Graph"), [this]()
		{
			TArray<FEntityInfo> Result;
			RaisedErrors->CaptureErrorsIn([this, &Result]() { Result = Subsystem->FindEntities(); });
			ExpectNoException();  // empty is a valid result; absence of a Scene Graph is not an error
		});

		It(TEXT("Returns empty for a name filter that matches nothing"), [this]()
		{
			TArray<FEntityInfo> Result;
			RaisedErrors->CaptureErrorsIn([this, &Result]()
			{
				Result = Subsystem->FindEntities(/*RootEntity=*/ nullptr, /*bRecursive=*/ true, TEXT("NoSuchEntity_ZZZ"));
			});
			ExpectNoException();
			TestTrue(TEXT("No matches yields empty"), Result.IsEmpty());
		});
	});

	Describe(TEXT("ListWorldRoots"), [this]()
	{
		It(TEXT("Reports the level a created entity lives in, and that level's root reaches it through FindEntities"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ExpectNoException();
			if (!TestNotNull(TEXT("Scratch entity created"), Entity))
			{
				return;
			}

			FSceneGraphWorldRoots Roots;
			RaisedErrors->CaptureErrorsIn([this, &Roots]() { Roots = Subsystem->ListWorldRoots(); });
			ExpectNoException();
			// Another open level may hold an entity still loading, which makes coverage Partial without this tool being wrong
			TestNotEqual(TEXT("Coverage is available"), Roots.Coverage.Status, ESceneGraphCoverageStatus::Unavailable);
			TestFalse(TEXT("At least one level has a scene graph"), Roots.Levels.IsEmpty());

			bool bReachedThroughRoot = false;
			for (const FSceneGraphWorldLevelInfo& Info : Roots.Levels)
			{
				TestNotNull(TEXT("Root handle is set"), Info.Root.Entity.Get());
				TestFalse(TEXT("Root display name is set"), Info.Root.DisplayName.IsEmpty());
				TestNotNull(TEXT("Root class is set"), Info.Root.EntityClass.Get());

				TArray<FEntityInfo> Found;
				RaisedErrors->CaptureErrorsIn([this, &Info, &Found]() { Found = Subsystem->FindEntities(Info.Root.Entity); });
				ExpectNoException();
				const bool bContainsEntity = Found.ContainsByPredicate(
					[Entity](const FEntityInfo& EntityInfo) { return EntityInfo.Entity == Entity; });
				if (bContainsEntity)
				{
					bReachedThroughRoot = true;
					const ULevel* PersistentLevel = GetEditorPersistentLevel();
					TestEqual(TEXT("LevelPackage is the persistent level's package"), Info.LevelPackage, PersistentLevel ? GetNameSafe(PersistentLevel->GetPackage()) : FString());
					// The root itself and the scratch entity, at least
					TestTrue(TEXT("Expanded count covers the root and the created entity"), Info.NumEntitiesExpanded >= 2);
					TestTrue(TEXT("Child count covers the created entity"), Info.NumChildren >= 1);
				}
			}
			TestTrue(TEXT("A reported root reaches the created entity through FindEntities"), bReachedThroughRoot);

			DeleteScratchEntity(Entity);
			ExpectNoException();
		});
	});

	Describe(TEXT("GetComponents"), [this]()
	{
		It(TEXT("Raises on a null entity"), [this]()
		{
			RaisedErrors->CaptureErrorsIn([this]() { Subsystem->GetComponents(nullptr); });
			ExpectExceptionContains(TEXT("No entity was provided"));
		});
	});

	Describe(TEXT("ListComponentClasses"), [this]()
	{
		It(TEXT("Lists concrete component classes, including the built-in transform component"), [this]()
		{
			FSceneGraphClassList List;
			RaisedErrors->CaptureErrorsIn([this, &List]() { List = Subsystem->ListComponentClasses(); });
			ExpectNoException();
			// Partial only while the registry scans, which an editor mid-startup can still be
			TestNotEqual(TEXT("Coverage is available"), List.Coverage.Status, ESceneGraphCoverageStatus::Unavailable);
			const TArray<FEntityClassInfo>& Classes = List.Classes;
			TestFalse(TEXT("Some component classes are listed"), Classes.IsEmpty());
			TestTrue(TEXT("The transform component class is listed"),
				Classes.ContainsByPredicate([](const FEntityClassInfo& ClassInfo) { return ClassInfo.ClassPath.ToString().Contains(TEXT("transform")); }));
			for (const FEntityClassInfo& ClassInfo : Classes)
			{
				TestTrue(TEXT("ClassPath is set"), ClassInfo.ClassPath.IsValid());
				TestFalse(TEXT("ClassName is set"), ClassInfo.ClassName.IsEmpty());
			}
		});

		It(TEXT("Excludes the verse::component base class itself"), [this]()
		{
			// Excluded because it is `class<abstract>` in Verse, unlike the concrete verse::entity base.
			const FString BasePath = verse::component::StaticClass()->GetPathName();
			TArray<FEntityClassInfo> Classes;
			RaisedErrors->CaptureErrorsIn([this, &Classes]() { Classes = Subsystem->ListComponentClasses().Classes; });
			ExpectNoException();
			TestFalse(TEXT("Base class is not listed"),
				Classes.ContainsByPredicate([&BasePath](const FEntityClassInfo& ClassInfo) { return ClassInfo.ClassPath.ToString() == BasePath; }));
		});

		It(TEXT("Omits engine-internal classes the editor hides"), [this]()
		{
			// tag_component is @hide_in_editor; AddComponent refuses it, so the list must not offer it either.
			const FString HiddenPath = verse::tag_component::StaticClass()->GetPathName();
			TArray<FEntityClassInfo> Classes;
			RaisedErrors->CaptureErrorsIn([this, &Classes]() { Classes = Subsystem->ListComponentClasses().Classes; });
			ExpectNoException();
			TestFalse(TEXT("Some component classes are listed"), Classes.IsEmpty());
			TestFalse(TEXT("tag_component is not listed"),
				Classes.ContainsByPredicate([&HiddenPath](const FEntityClassInfo& ClassInfo) { return ClassInfo.ClassPath.ToString() == HiddenPath; }));
		});

		It(TEXT("Returns empty for a name filter that matches nothing"), [this]()
		{
			TArray<FEntityClassInfo> Classes;
			RaisedErrors->CaptureErrorsIn([this, &Classes]() { Classes = Subsystem->ListComponentClasses(TEXT("NoSuchClass_ZZZ")).Classes; });
			ExpectNoException();
			TestTrue(TEXT("No matches yields empty"), Classes.IsEmpty());
		});

		It(TEXT("Narrows results by name filter"), [this]()
		{
			TArray<FEntityClassInfo> Filtered;
			RaisedErrors->CaptureErrorsIn([this, &Filtered]() { Filtered = Subsystem->ListComponentClasses(TEXT("transform")).Classes; });
			ExpectNoException();
			TestFalse(TEXT("Transform filter still finds the transform component"), Filtered.IsEmpty());
			for (const FEntityClassInfo& ClassInfo : Filtered)
			{
				TestTrue(TEXT("Every result matches the filter"), ClassInfo.ClassName.Contains(TEXT("transform")));
			}
		});
	});

	Describe(TEXT("ListEntityClasses"), [this]()
	{
		It(TEXT("Returns without error and lists well-formed entries"), [this]()
		{
			// A bare editor may have few concrete entity subclasses loaded, so non-empty is not asserted;
			// what's pinned is that it doesn't error and every entry is well-formed.
			FSceneGraphClassList List;
			RaisedErrors->CaptureErrorsIn([this, &List]() { List = Subsystem->ListEntityClasses(); });
			ExpectNoException();
			TestNotEqual(TEXT("Coverage is available"), List.Coverage.Status, ESceneGraphCoverageStatus::Unavailable);
			for (const FEntityClassInfo& ClassInfo : List.Classes)
			{
				TestTrue(TEXT("ClassPath is set"), ClassInfo.ClassPath.IsValid());
				TestFalse(TEXT("ClassName is set"), ClassInfo.ClassName.IsEmpty());
			}
		});

		It(TEXT("Includes the verse::entity base class itself"), [this]()
		{
			// Unlike a bare component, a bare entity is a usable container, so it is offered.
			const FString BasePath = verse::entity::StaticClass()->GetPathName();
			TArray<FEntityClassInfo> Classes;
			RaisedErrors->CaptureErrorsIn([this, &Classes]() { Classes = Subsystem->ListEntityClasses().Classes; });
			ExpectNoException();
			TestTrue(TEXT("Base class is listed"),
				Classes.ContainsByPredicate([&BasePath](const FEntityClassInfo& ClassInfo) { return ClassInfo.ClassPath.ToString() == BasePath; }));
		});

		It(TEXT("Omits engine-internal classes the editor hides"), [this]()
		{
			// level_entity is @hide_in_editor; CreateEntity refuses it, so the list must not offer it either.
			const FString RootPath = verse::level_entity::StaticClass()->GetPathName();
			TArray<FEntityClassInfo> Classes;
			RaisedErrors->CaptureErrorsIn([this, &Classes]() { Classes = Subsystem->ListEntityClasses().Classes; });
			ExpectNoException();
			TestFalse(TEXT("Some entity classes are listed"), Classes.IsEmpty());
			TestFalse(TEXT("level_entity is not listed"),
				Classes.ContainsByPredicate([&RootPath](const FEntityClassInfo& ClassInfo) { return ClassInfo.ClassPath.ToString() == RootPath; }));
		});
	});

	// The caller's argument conversion (the registry's reference converter, or Python's) resolves and
	// type-checks the entity/class handles before a tool runs, so what stays reachable in-tool is the
	// null-handle and null-class guards (the engine create/attach paths check()-crash on those) plus the
	// offered-class gate. The success round-trip lives in "Lifecycle round-trip".
	Describe(TEXT("CreateEntity"), [this]()
	{
		It(TEXT("Raises on a null entity class"), [this]()
		{
			RaisedErrors->CaptureErrorsIn([this]()
			{
				Subsystem->CreateEntity(nullptr, FTransform::Identity, FString());
			});
			ExpectExceptionContains(TEXT("No entity class was provided"));
		});

		It(TEXT("Raises on an engine-internal entity class"), [this]()
		{
			RaisedErrors->CaptureErrorsIn([this]()
			{
				Subsystem->CreateEntity(
					verse::level_entity::StaticClass(), FTransform::Identity, FString());
			});
			ExpectExceptionContains(TEXT("engine-internal entity class"));
		});

		It(TEXT("Places an entity created under a parent at the given world transform"), [this]()
		{
			UBaseEntity* Parent = CreateScratchEntity();
			// Deleting the parent also deletes the child.
			ON_SCOPE_EXIT
			{
				DeleteScratchEntity(Parent);
			};
			ExpectNoException();
			if (!Parent)
			{
				return;
			}

			// Rotated and scaled, so a transform applied relative to the parent lands somewhere else.
			const FTransform ParentTransform(FRotator(0.f, 90.f, 0.f), FVector(1000.f, 2000.f, 300.f), FVector(2.f));
			const FTransform ChildWorldTransform(FVector(1000.f, 2000.f, 600.f));
			FTransform ChildTransformAfter;
			RaisedErrors->CaptureErrorsIn([this, Parent, &ParentTransform, &ChildWorldTransform, &ChildTransformAfter]()
			{
				Subsystem->SetEntityTransform(Parent, ParentTransform);
				const FEntityInfo Child = Subsystem->CreateEntity(
					verse::entity::StaticClass(), ChildWorldTransform, TEXT("ToolsetPropTestChild"), Parent);
				ChildTransformAfter = Subsystem->GetEntityTransform(Child.Entity);
			});
			ExpectNoException();
			TestTrue(TEXT("The world location is the one asked for"),
				ChildTransformAfter.GetLocation().Equals(ChildWorldTransform.GetLocation()));
			TestTrue(TEXT("The world rotation is the one asked for"),
				ChildTransformAfter.GetRotation().Equals(ChildWorldTransform.GetRotation()));
			TestTrue(TEXT("The world scale is the one asked for"),
				ChildTransformAfter.GetScale3D().Equals(ChildWorldTransform.GetScale3D()));
		});
	});

	Describe(TEXT("AddComponent"), [this]()
	{
		It(TEXT("Raises on a null entity"), [this]()
		{
			RaisedErrors->CaptureErrorsIn([this]()
			{
				Subsystem->AddComponent(nullptr, verse::component::StaticClass());
			});
			ExpectExceptionContains(TEXT("No entity was provided"));
		});

		It(TEXT("Raises on a null component class"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, Entity]() { Subsystem->AddComponent(Entity, nullptr); });
			ExpectExceptionContains(TEXT("No component class was provided"));

			DeleteScratchEntity(Entity);
			ExpectNoException();
		});

		It(TEXT("Raises on an engine-internal component class"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			// tag_component is @hide_in_editor, so ListComponentClasses omits it and AddComponent must refuse it.
			RaisedErrors->CaptureErrorsIn([this, Entity]()
			{
				Subsystem->AddComponent(Entity, verse::tag_component::StaticClass());
			});
			ExpectExceptionContains(TEXT("engine-internal component class"));

			DeleteScratchEntity(Entity);
			ExpectNoException();
		});

		It(TEXT("Raises on a superseded component class"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			// Faked on a live class: reinstancing only ever flags a transient REINST_ duplicate, so there is
			// nothing a spec can recompile to produce one. Same technique as VerseTagsTest's retired tag.
			TArray<FEntityComponentInfo> Components;
			RaisedErrors->CaptureErrorsIn([this, &Components, Entity]() { Components = Subsystem->GetComponents(Entity); });
			ExpectNoException();
			TestFalse(TEXT("Entity has an auto-added component to fake"), Components.IsEmpty());
			if (UClass* AutoAddedClass = Components.IsEmpty() ? nullptr : Components[0].ComponentClass.Get())
			{
				const EClassFlags SavedFlags = AutoAddedClass->ClassFlags;
				// Hidden as well, which is how a dead Verse class really arrives.
				// That makes this an ordering test: swapping the first two arms reports the wrong reason.
				AutoAddedClass->ClassFlags |= CLASS_NewerVersionExists | CLASS_Hidden;
				ON_SCOPE_EXIT { AutoAddedClass->ClassFlags = SavedFlags; };

				RaisedErrors->CaptureErrorsIn([this, Entity, AutoAddedClass]() { Subsystem->AddComponent(Entity, AutoAddedClass); });
				ExpectExceptionContains(TEXT("superseded by a newer compiled version"));
			}

			DeleteScratchEntity(Entity);
			ExpectNoException();
		});

		It(TEXT("Raises on a Blueprint skeleton component class"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			// Faked through IsClassABlueprintSkeleton's fallback branch (RF_Transient +
			// CLASS_CompiledFromBlueprint): authoring a real prefab just to reach its SKEL_ class would pull
			// the asset registry and the Kismet compiler into a spec that only needs the gate to fire. Faked
			// on the live class because a stand-in would fail the verse::component cast before ever reaching
			// the gate; the window is one call that raises before touching the engine.
			TArray<FEntityComponentInfo> Components;
			RaisedErrors->CaptureErrorsIn([this, &Components, Entity]() { Components = Subsystem->GetComponents(Entity); });
			ExpectNoException();
			TestFalse(TEXT("Entity has an auto-added component to fake"), Components.IsEmpty());
			if (UClass* AutoAddedClass = Components.IsEmpty() ? nullptr : Components[0].ComponentClass.Get())
			{
				const EClassFlags SavedFlags = AutoAddedClass->ClassFlags;
				const bool bWasTransient = AutoAddedClass->HasAnyFlags(RF_Transient);
				AutoAddedClass->ClassFlags |= CLASS_CompiledFromBlueprint;
				AutoAddedClass->SetFlags(RF_Transient);
				ON_SCOPE_EXIT
				{
					AutoAddedClass->ClassFlags = SavedFlags;
					if (!bWasTransient)
					{
						AutoAddedClass->ClearFlags(RF_Transient);
					}
				};

				RaisedErrors->CaptureErrorsIn([this, Entity, AutoAddedClass]() { Subsystem->AddComponent(Entity, AutoAddedClass); });
				ExpectExceptionContains(TEXT("is a Blueprint skeleton"));
			}

			DeleteScratchEntity(Entity);
			ExpectNoException();
		});

		It(TEXT("Raises when a component of that type already exists"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			// CreateEntity auto-adds a transform component; re-adding its class must be refused.
			TArray<FEntityComponentInfo> Components;
			RaisedErrors->CaptureErrorsIn([this, &Components, Entity]() { Components = Subsystem->GetComponents(Entity); });
			ExpectNoException();
			if (!Components.IsEmpty() && Components[0].ComponentClass)
			{
				RaisedErrors->CaptureErrorsIn([this, Entity, &Components]() { Subsystem->AddComponent(Entity, Components[0].ComponentClass); });
				ExpectExceptionContains(TEXT("already exists"));
			}

			DeleteScratchEntity(Entity);
			ExpectNoException();
		});
	});

	Describe(TEXT("DeleteEntity"), [this]()
	{
		It(TEXT("Raises on a null entity"), [this]()
		{
			RaisedErrors->CaptureErrorsIn([this]() { Subsystem->DeleteEntity(nullptr); });
			ExpectExceptionContains(TEXT("No entity was provided"));
		});

		It(TEXT("Raises on the level's own root entity"), [this]()
		{
			// The scratch entity is only here to force the level's ALevelEntity actor into existence.
			UBaseEntity* Scratch = CreateScratchEntity();
			ExpectNoException();
			if (!Scratch)
			{
				return;
			}

			ULevel* Level = GetEditorPersistentLevel();
			ALevelEntity* LevelEntityActor = Level ? ALevelEntity::GetLevelEntityActor(Level) : nullptr;
			if (TestNotNull(TEXT("Level entity actor exists"), LevelEntityActor))
			{
				// Safe despite targeting the live editor world's root: the handle comes from GetLevelEntity(),
				// exactly the identity the guard's first clause tests, so the refusal cannot depend on world state.
				RaisedErrors->CaptureErrorsIn([this, LevelEntityActor]()
				{
					Subsystem->DeleteEntity(LevelEntityActor->GetLevelEntity());
				});
				ExpectExceptionContains(TEXT("the engine created and owns"));
			}

			DeleteScratchEntity(Scratch);
			ExpectNoException();
		});

		It(TEXT("Raises on a nested level entity"), [this]()
		{
			// UEntityElementWorldInterface::CanDeleteElement refuses every level_entity, not just the
			// level's own root, so the subsystem matches the editor rather than only catching the root.
			ULevel* Level = GetEditorPersistentLevel();
			if (!TestNotNull(TEXT("Editor persistent level"), Level))
			{
				return;
			}
			ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Level);
			if (!TestNotNull(TEXT("Level entity actor exists"), LevelEntityActor))
			{
				return;
			}

			verse::entity* Nested = UE::SceneGraphUtil::CreateEntity(
				UE::SceneGraphUtil::FCreateEntityParams(Level, verse::level_entity::StaticClass())
					.SetParentEntity(LevelEntityActor->GetLevelEntity())
					.SetEntityName(FName("ToolsetNestedLevelEntityTest")));

			RaisedErrors->CaptureErrorsIn([this, Nested]() { Subsystem->DeleteEntity(Nested); });
			ExpectExceptionContains(TEXT("the engine created and owns"));

			// Refused by design, so the subsystem cannot clean this up; go through the engine.
			if (IsValid(Nested))
			{
				LevelEntityActor->DestroyEntity(Nested);
			}
		});

		It(TEXT("Deletes a root the engine does not own"), [this]()
		{
			// A nested simulation_entity: IsRootEntity() is true, but it is not a level_entity, not its
			// level's own root and not a top root in the world, so the guard must let it through. This is
			// the placed-simulation-prefab shape: a prefab's root is a simulation_entity subclass whose
			// class is generated per asset, so the base class reaches the same fall-through with no asset
			// to author. Built through the engine, since CreateEntity refuses a hidden class.
			ULevel* Level = GetEditorPersistentLevel();
			if (!TestNotNull(TEXT("Editor persistent level"), Level))
			{
				return;
			}
			ALevelEntity* LevelEntityActor = ALevelEntity::GetLevelEntityActor(Level);
			if (!TestNotNull(TEXT("Level entity actor exists"), LevelEntityActor))
			{
				return;
			}

			// Parent explicitly: the level constructor for FCreateEntityParams leaves ParentEntity null, and
			// a parentless root is exactly what IsTopRootEntityInWorld refuses.
			verse::entity* NestedRoot = UE::SceneGraphUtil::CreateEntity(
				UE::SceneGraphUtil::FCreateEntityParams(Level, verse::simulation_entity::StaticClass())
					.SetParentEntity(LevelEntityActor->GetLevelEntity())
					.SetEntityName(FName("ToolsetNestedRootTest")));
			TestTrue(TEXT("Constructed entity is a root"), NestedRoot->IsRootEntity());

			// Positive control: without it, an unrelated regression that hides the entity from FindEntities
			// would satisfy the post-delete check below and the spec would pass having deleted nothing.
			TArray<FEntityInfo> Before;
			RaisedErrors->CaptureErrorsIn([this, &Before]()
			{
				Before = Subsystem->FindEntities(nullptr, true, TEXT("ToolsetNestedRootTest"));
			});
			ExpectNoException();
			TestFalse(TEXT("Root is findable before delete"), Before.IsEmpty());

			RaisedErrors->CaptureErrorsIn([this, NestedRoot]() { Subsystem->DeleteEntity(NestedRoot); });
			const bool bDeleted = RaisedErrors->GetErrors().IsEmpty();
			ExpectNoException();

			TArray<FEntityInfo> Found;
			RaisedErrors->CaptureErrorsIn([this, &Found]()
			{
				Found = Subsystem->FindEntities(nullptr, true, TEXT("ToolsetNestedRootTest"));
			});
			ExpectNoException();
			// Filtered by the unique test name, so emptiness means gone without touching the freed pointer.
			TestTrue(TEXT("Root gone after delete"), Found.IsEmpty());

			// This one was built outside a transaction, so undo cannot reclaim it: clean up by hand rather
			// than leaving a root parented under the editor world for the rest of the session.
			if (!bDeleted && IsValid(NestedRoot))
			{
				LevelEntityActor->DestroyEntity(NestedRoot);
			}
		});
	});

	Describe(TEXT("RemoveComponent"), [this]()
	{
		It(TEXT("Raises on a null entity"), [this]()
		{
			RaisedErrors->CaptureErrorsIn([this]()
			{
				Subsystem->RemoveComponent(nullptr, verse::component::StaticClass());
			});
			ExpectExceptionContains(TEXT("No entity was provided"));
		});
	});

	// End-to-end create -> list -> delete round-trip, feasible because DeleteEntity gives a clean
	// teardown. Pins DeleteEntity's success path plus CreateEntity / FindEntities on real content.
	// AddComponent / RemoveComponent SUCCESS is left to live in-editor validation: CreateEntity auto-adds
	// only a transform_component, and pinning a removable component here would mean betting on a
	// hard-coded concrete component class plus its remove/re-add semantics. Their guards are covered above.
	Describe(TEXT("Lifecycle round-trip"), [this]()
	{
		It(TEXT("create -> list -> delete -> gone"), [this]()
		{
			FEntityInfo Created;
			RaisedErrors->CaptureErrorsIn([this, &Created]()
			{
				Created = Subsystem->CreateEntity(
					verse::entity::StaticClass(), FTransform::Identity, TEXT("ToolsetRoundTripTest"));
			});
			ExpectNoException();
			UBaseEntity* const CreatedEntity = Created.Entity;
			if (!TestNotNull(TEXT("Entity created"), CreatedEntity))
			{
				return;  // nothing to clean up
			}

			// Appears in a name-filtered list.
			{
				TArray<FEntityInfo> Found;
				RaisedErrors->CaptureErrorsIn([this, &Found]() { Found = Subsystem->FindEntities(nullptr, true, TEXT("ToolsetRoundTripTest")); });
				ExpectNoException();
				TestTrue(TEXT("Created entity is listed"),
					Found.ContainsByPredicate([CreatedEntity](const FEntityInfo& EntityInfo) { return EntityInfo.Entity == CreatedEntity; }));
			}

			// Delete and confirm it's gone (always runs, so it cleans up even if the assert above failed).
			RaisedErrors->CaptureErrorsIn([this, CreatedEntity]() { Subsystem->DeleteEntity(CreatedEntity); });
			ExpectNoException();
			{
				TArray<FEntityInfo> Found;
				RaisedErrors->CaptureErrorsIn([this, &Found]() { Found = Subsystem->FindEntities(nullptr, true, TEXT("ToolsetRoundTripTest")); });
				ExpectNoException();
				// Filtered by the unique test name, so emptiness means gone without comparing against the now-freed CreatedEntity pointer.
				TestTrue(TEXT("Entity gone after delete"), Found.IsEmpty());
			}
		});
	});

	Describe(TEXT("Entity transform"), [this]()
	{
		It(TEXT("GetEntityTransform raises on a null entity"), [this]()
		{
			RaisedErrors->CaptureErrorsIn([this]() { Subsystem->GetEntityTransform(nullptr); });
			ExpectExceptionContains(TEXT("No entity was provided"));
		});

		It(TEXT("Round-trips an entity's world transform through set then get"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			const FTransform Target(FRotator(0.f, 90.f, 0.f), FVector(100.f, 200.f, 300.f), FVector(2.f, 2.f, 2.f));

			RaisedErrors->CaptureErrorsIn([this, Entity, &Target]() { Subsystem->SetEntityTransform(Entity, Target); });
			ExpectNoException();

			FTransform ReadBack;
			RaisedErrors->CaptureErrorsIn([this, &ReadBack, Entity]() { ReadBack = Subsystem->GetEntityTransform(Entity); });
			ExpectNoException();
			TestTrue(TEXT("GetEntityTransform location matches the set value"),
				ReadBack.GetLocation().Equals(Target.GetLocation()));

			DeleteScratchEntity(Entity);
			ExpectNoException();
		});
	});

	Describe(TEXT("ReparentEntity"), [this]()
	{
		It(TEXT("Raises on a null entity"), [this]()
		{
			RaisedErrors->CaptureErrorsIn([this]() { Subsystem->ReparentEntity(nullptr); });
			ExpectExceptionContains(TEXT("No entity was provided"));
		});

		It(TEXT("Moves an entity under a new parent, then back out to the root"), [this]()
		{
			UBaseEntity* Moved = CreateScratchEntity();
			UBaseEntity* NewParent = CreateScratchEntity();
			// Moved first: deleting the parent would cascade to it.
			ON_SCOPE_EXIT
			{
				DeleteScratchEntity(Moved);
				DeleteScratchEntity(NewParent);
			};
			ExpectNoException();
			TestNotNull(TEXT("The entity to move was created"), Moved);
			TestNotNull(TEXT("The new parent was created"), NewParent);
			if (!Moved || !NewParent)
			{
				return;
			}

			FEntityInfo Result;
			RaisedErrors->CaptureErrorsIn([this, &Result, Moved, NewParent]() { Result = Subsystem->ReparentEntity(Moved, NewParent); });
			ExpectNoException();
			TestTrue(TEXT("The same entity is returned, so the move kept its identity"), Result.Entity == Moved);

			TArray<FEntityInfo> Children;
			RaisedErrors->CaptureErrorsIn([this, &Children, NewParent]()
			{
				Children = Subsystem->FindEntities(NewParent, /*bRecursive=*/ false);
			});
			ExpectNoException();
			TestTrue(TEXT("The entity is a child of the new parent"),
				Children.ContainsByPredicate([Moved](const FEntityInfo& EntityInfo) { return EntityInfo.Entity == Moved; }));

			// Omitting the parent moves it to the top of its own hierarchy, here the level's root.
			RaisedErrors->CaptureErrorsIn([this, Moved]() { Subsystem->ReparentEntity(Moved); });
			ExpectNoException();

			RaisedErrors->CaptureErrorsIn([this, &Children, NewParent]()
			{
				Children = Subsystem->FindEntities(NewParent, /*bRecursive=*/ false);
			});
			ExpectNoException();
			TestFalse(TEXT("The entity is no longer a child of that parent"),
				Children.ContainsByPredicate([Moved](const FEntityInfo& EntityInfo) { return EntityInfo.Entity == Moved; }));
		});

		It(TEXT("Keeps the entity's world transform, as the outliner does"), [this]()
		{
			UBaseEntity* Moved = CreateScratchEntity();
			UBaseEntity* NewParent = CreateScratchEntity();
			ON_SCOPE_EXIT
			{
				DeleteScratchEntity(Moved);
				DeleteScratchEntity(NewParent);
			};
			ExpectNoException();
			if (!Moved || !NewParent)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, NewParent]()
			{
				Subsystem->SetEntityTransform(NewParent, FTransform(FVector(0.f, 0.f, 500.f)));
			});
			ExpectNoException();

			FTransform WorldAfter;
			RaisedErrors->CaptureErrorsIn([this, Moved, NewParent, &WorldAfter]()
			{
				Subsystem->ReparentEntity(Moved, NewParent);
				WorldAfter = Subsystem->GetEntityTransform(Moved);
			});
			ExpectNoException();
			TestTrue(TEXT("The world location is unchanged"), WorldAfter.GetLocation().Equals(FVector::ZeroVector));
		});

		It(TEXT("Raises when the entity is already a child of the target"), [this]()
		{
			UBaseEntity* Moved = CreateScratchEntity();
			UBaseEntity* NewParent = CreateScratchEntity();
			ON_SCOPE_EXIT
			{
				DeleteScratchEntity(Moved);
				DeleteScratchEntity(NewParent);
			};
			ExpectNoException();
			TestNotNull(TEXT("The entity to move was created"), Moved);
			TestNotNull(TEXT("The new parent was created"), NewParent);
			if (!Moved || !NewParent)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, Moved, NewParent]() { Subsystem->ReparentEntity(Moved, NewParent); });
			ExpectNoException();

			RaisedErrors->CaptureErrorsIn([this, Moved, NewParent]() { Subsystem->ReparentEntity(Moved, NewParent); });
			ExpectExceptionContains(TEXT("is already a child of"));

			RaisedErrors->CaptureErrorsIn([this, Moved]() { Subsystem->ReparentEntity(Moved); });
			ExpectNoException();
		});

		It(TEXT("Raises on a move that would make the hierarchy circular"), [this]()
		{
			UBaseEntity* Parent = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Parent); };
			ExpectNoException();
			if (!TestNotNull(TEXT("The parent entity was created"), Parent))
			{
				return;
			}

			// Under itself, and under its own descendant: both refused by the engine's parenting check.
			RaisedErrors->CaptureErrorsIn([this, Parent]() { Subsystem->ReparentEntity(Parent, Parent); });
			ExpectExceptionContains(TEXT("Cannot move"));

			FEntityInfo Child;
			RaisedErrors->CaptureErrorsIn([this, &Child, Parent]()
			{
				Child = Subsystem->CreateEntity(
					verse::entity::StaticClass(), FTransform::Identity, TEXT("ToolsetReparentChild"), Parent);
			});
			ExpectNoException();
			if (!Child.Entity)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, Parent, &Child]() { Subsystem->ReparentEntity(Parent, Child.Entity); });
			ExpectExceptionContains(TEXT("Cannot move"));
		});

		It(TEXT("Raises on the level's own root entity"), [this]()
		{
			// The scratch entity is only here to force the level's ALevelEntity actor into existence.
			UBaseEntity* Scratch = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Scratch); };
			ExpectNoException();
			if (!Scratch)
			{
				return;
			}

			ULevel* Level = GetEditorPersistentLevel();
			ALevelEntity* LevelEntityActor = Level ? ALevelEntity::GetLevelEntityActor(Level) : nullptr;
			if (!TestNotNull(TEXT("Level entity actor exists"), LevelEntityActor))
			{
				return;
			}

			// Safe on the live editor world's root: the refusal is decided before anything is mutated.
			RaisedErrors->CaptureErrorsIn([this, LevelEntityActor, Scratch]()
			{
				Subsystem->ReparentEntity(LevelEntityActor->GetLevelEntity(), Scratch);
			});
			ExpectExceptionContains(TEXT("the engine created and owns"));
		});
	});

	Describe(TEXT("RenameEntity"), [this]()
	{
		It(TEXT("Raises on a null entity"), [this]()
		{
			RaisedErrors->CaptureErrorsIn([this]() { Subsystem->RenameEntity(nullptr, TEXT("Name")); });
			ExpectExceptionContains(TEXT("No entity was provided"));
		});

		It(TEXT("Raises on an empty name"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, Entity]() { Subsystem->RenameEntity(Entity, TEXT("")); });
			ExpectExceptionContains(TEXT("A new name is required"));
		});

		It(TEXT("Raises on a name an object name cannot hold"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, Entity]() { Subsystem->RenameEntity(Entity, TEXT("Bad/Name")); });
			ExpectExceptionContains(TEXT("is not a valid entity name"));
		});

		It(TEXT("Renames an entity to a name containing a space"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			// The space is the one character allowed here that the object-name deny list rejects, so
			// pin it: it resolves fine in an entity name and the outliner accepts it.
			const FString NewName = FString::Printf(
				TEXT("Toolset Renamed %s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));

			FEntityInfo Result;
			RaisedErrors->CaptureErrorsIn([this, &Result, Entity, &NewName]() { Result = Subsystem->RenameEntity(Entity, NewName); });
			ExpectNoException();
			TestTrue(TEXT("The reported name starts with the requested name"), Result.DisplayName.StartsWith(NewName));
		});

		It(TEXT("Trims whitespace around a new name"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			// Surrounding spaces go, as the rename widget trims them; interior ones stay.
			const FString NewName = FString::Printf(
				TEXT("Toolset Trimmed %s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));

			FEntityInfo Result;
			RaisedErrors->CaptureErrorsIn([this, &Result, Entity, &NewName]()
			{
				Result = Subsystem->RenameEntity(Entity, FString::Printf(TEXT("  %s  "), *NewName));
			});
			ExpectNoException();
			TestTrue(TEXT("The reported name starts with the trimmed name"), Result.DisplayName.StartsWith(NewName));
		});

		It(TEXT("Renames an entity, keeping its uniquifying suffix"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			// Unique per run, so the search below cannot match a leftover from an earlier one.
			const FString NewName = FString::Printf(
				TEXT("ToolsetRenamed_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));

			FEntityInfo Result;
			RaisedErrors->CaptureErrorsIn([this, &Result, Entity, &NewName]() { Result = Subsystem->RenameEntity(Entity, NewName); });
			ExpectNoException();
			TestTrue(TEXT("The same entity is returned, so the rename kept its identity"), Result.Entity == Entity);
			TestTrue(TEXT("The reported name starts with the requested name"), Result.DisplayName.StartsWith(NewName));
			TestTrue(TEXT("The reported name is not the requested name alone"), Result.DisplayName != NewName);

			TArray<FEntityInfo> Found;
			RaisedErrors->CaptureErrorsIn([this, &Found, &NewName]()
			{
				Found = Subsystem->FindEntities(nullptr, /*bRecursive=*/ true, NewName);
			});
			ExpectNoException();
			TestFalse(TEXT("The entity is findable under its new name"), Found.IsEmpty());

			// A second rename must reuse the suffix rather than mint a new one, which is what makes
			// the suffix stable enough to be worth re-appending at all.
			const FString SecondName = NewName + TEXT("Again");
			FEntityInfo SecondResult;
			RaisedErrors->CaptureErrorsIn([this, &SecondResult, Entity, &SecondName]()
			{
				SecondResult = Subsystem->RenameEntity(Entity, SecondName);
			});
			ExpectNoException();
			TestEqual(TEXT("The entity keeps the suffix it already had"),
				SecondResult.DisplayName.RightChop(SecondName.Len()),
				Result.DisplayName.RightChop(NewName.Len()));
		});

		It(TEXT("Raises on the reserved name None"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!TestNotNull(TEXT("The entity to rename was created"), Entity))
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, Entity]() { Subsystem->RenameEntity(Entity, TEXT("none")); });
			ExpectExceptionContains(TEXT("reserved name"));
		});

		It(TEXT("Raises on a name too long for an object name"), [this]()
		{
			UBaseEntity* Entity = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!TestNotNull(TEXT("The entity to rename was created"), Entity))
			{
				return;
			}

			// Refused before the engine sees it: storing an over-long name asserts, and the engine
			// rename's dry run does not catch it.
			RaisedErrors->CaptureErrorsIn([this, Entity]()
			{
				Subsystem->RenameEntity(Entity, FString::ChrN(NAME_SIZE, TEXT('A')));
			});
			ExpectExceptionContains(TEXT("must be shorter than"));
		});

		It(TEXT("Raises on the level's own root entity"), [this]()
		{
			UBaseEntity* Scratch = CreateScratchEntity();
			ON_SCOPE_EXIT { DeleteScratchEntity(Scratch); };
			ExpectNoException();
			if (!Scratch)
			{
				return;
			}

			ULevel* Level = GetEditorPersistentLevel();
			ALevelEntity* LevelEntityActor = Level ? ALevelEntity::GetLevelEntityActor(Level) : nullptr;
			if (!TestNotNull(TEXT("Level entity actor exists"), LevelEntityActor))
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, LevelEntityActor]()
			{
				Subsystem->RenameEntity(LevelEntityActor->GetLevelEntity(), TEXT("NotTheRoot"));
			});
			ExpectExceptionContains(TEXT("the engine created and owns"));
		});
	});

	Describe(TEXT("Prefab template"), [this]()
	{
		It(TEXT("Lists a prefab's contents from its template root"), [this]()
		{
			UEntityPrefab* Prefab = nullptr;
			UBaseEntity* Root = CreateScratchPrefab(Prefab);
			ON_SCOPE_EXIT { DeleteScratchPrefab(Prefab); };
			TestNotNull(TEXT("Scratch prefab has a template root entity"), Root);
			if (!Root)
			{
				return;
			}

			TArray<FEntityInfo> Contents;
			RaisedErrors->CaptureErrorsIn([this, &Contents, Root]() { Contents = Subsystem->FindEntities(Root); });
			ExpectNoException();  // an empty prefab lists nothing, and that is not an error
		});

		It(TEXT("Creates, transforms, then deletes an entity inside a prefab template"), [this]()
		{
			UEntityPrefab* Prefab = nullptr;
			UBaseEntity* Root = CreateScratchPrefab(Prefab);
			ON_SCOPE_EXIT { DeleteScratchPrefab(Prefab); };
			TestNotNull(TEXT("Scratch prefab has a template root entity"), Root);
			if (!Root)
			{
				return;
			}

			FEntityInfo Child;
			RaisedErrors->CaptureErrorsIn([this, &Child, Root]()
			{
				Child = Subsystem->CreateEntity(
					verse::entity::StaticClass(), FTransform::Identity, TEXT("TemplateChild"), Root);
			});
			ExpectNoException();
			TestNotNull(TEXT("CreateEntity returns the new template entity"), Child.Entity.Get());
			if (!Child.Entity)
			{
				return;
			}

			// The prefab root is the frame of reference: a template belongs to no world.
			const FTransform Target(FRotator::ZeroRotator, FVector(10.f, 20.f, 30.f), FVector::OneVector);
			RaisedErrors->CaptureErrorsIn([this, &Child, &Target]() { Subsystem->SetEntityTransform(Child.Entity, Target); });
			ExpectNoException();

			FTransform ReadBack;
			RaisedErrors->CaptureErrorsIn([this, &ReadBack, &Child]() { ReadBack = Subsystem->GetEntityTransform(Child.Entity); });
			ExpectNoException();
			TestTrue(TEXT("Template transform round-trips"), ReadBack.GetLocation().Equals(Target.GetLocation()));

			RaisedErrors->CaptureErrorsIn([this, &Child]() { Subsystem->DeleteEntity(Child.Entity); });
			ExpectNoException();
		});

		It(TEXT("Refuses to delete a prefab's root entity"), [this]()
		{
			UEntityPrefab* Prefab = nullptr;
			UBaseEntity* Root = CreateScratchPrefab(Prefab);
			ON_SCOPE_EXIT { DeleteScratchPrefab(Prefab); };
			TestNotNull(TEXT("Scratch prefab has a template root entity"), Root);
			if (!Root)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, Root]() { Subsystem->DeleteEntity(Root); });
			ExpectExceptionContains(TEXT("prefab's root entity"));
		});

		It(TEXT("Refuses to move or rename a prefab's root entity"), [this]()
		{
			UEntityPrefab* Prefab = nullptr;
			UBaseEntity* Root = CreateScratchPrefab(Prefab);
			ON_SCOPE_EXIT { DeleteScratchPrefab(Prefab); };
			TestNotNull(TEXT("Scratch prefab has a template root entity"), Root);
			if (!Root)
			{
				return;
			}

			FEntityInfo Child;
			RaisedErrors->CaptureErrorsIn([this, &Child, Root]()
			{
				Child = Subsystem->CreateEntity(
					verse::entity::StaticClass(), FTransform::Identity, TEXT("TemplateChild"), Root);
			});
			ExpectNoException();
			if (!Child.Entity)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, Root, &Child]() { Subsystem->ReparentEntity(Root, Child.Entity); });
			ExpectExceptionContains(TEXT("prefab's root entity"));

			RaisedErrors->CaptureErrorsIn([this, Root]() { Subsystem->RenameEntity(Root, TEXT("NotTheRoot")); });
			ExpectExceptionContains(TEXT("prefab's root entity"));
		});

		It(TEXT("Moves an entity between parents inside a prefab template"), [this]()
		{
			UEntityPrefab* Prefab = nullptr;
			UBaseEntity* Root = CreateScratchPrefab(Prefab);
			ON_SCOPE_EXIT { DeleteScratchPrefab(Prefab); };
			TestNotNull(TEXT("Scratch prefab has a template root entity"), Root);
			if (!Root)
			{
				return;
			}

			FEntityInfo First;
			FEntityInfo Second;
			RaisedErrors->CaptureErrorsIn([this, &First, Root, &Second]()
			{
				First = Subsystem->CreateEntity(
					verse::entity::StaticClass(), FTransform::Identity, TEXT("TemplateFirst"), Root);
				Second = Subsystem->CreateEntity(
					verse::entity::StaticClass(), FTransform::Identity, TEXT("TemplateSecond"), Root);
			});
			ExpectNoException();
			if (!First.Entity || !Second.Entity)
			{
				return;
			}

			// Both sides are in the same world, so the cross-world check has to let this through.
			RaisedErrors->CaptureErrorsIn([this, &Second, &First]() { Subsystem->ReparentEntity(Second.Entity, First.Entity); });
			ExpectNoException();

			TArray<FEntityInfo> Children;
			RaisedErrors->CaptureErrorsIn([this, &Children, &First]()
			{
				Children = Subsystem->FindEntities(First.Entity, /*bRecursive=*/ false);
			});
			ExpectNoException();
			TestTrue(TEXT("The entity is a child of the other template entity"),
				Children.ContainsByPredicate([&Second](const FEntityInfo& EntityInfo) { return EntityInfo.Entity == Second.Entity; }));

			// Omitting the parent inside a template resolves to the template root. The generic parent
			// walk cannot find it, since a template root does not report itself a root entity.
			RaisedErrors->CaptureErrorsIn([this, &Second]() { Subsystem->ReparentEntity(Second.Entity); });
			ExpectNoException();

			RaisedErrors->CaptureErrorsIn([this, &Children, Root]()
			{
				Children = Subsystem->FindEntities(Root, /*bRecursive=*/ false);
			});
			ExpectNoException();
			TestTrue(TEXT("The entity is back under the template root"),
				Children.ContainsByPredicate([&Second](const FEntityInfo& EntityInfo) { return EntityInfo.Entity == Second.Entity; }));
		});

		It(TEXT("Renames an entity inside a prefab template"), [this]()
		{
			UEntityPrefab* Prefab = nullptr;
			UBaseEntity* Root = CreateScratchPrefab(Prefab);
			ON_SCOPE_EXIT { DeleteScratchPrefab(Prefab); };
			TestNotNull(TEXT("Scratch prefab has a template root entity"), Root);
			if (!Root)
			{
				return;
			}

			FEntityInfo Child;
			RaisedErrors->CaptureErrorsIn([this, &Child, Root]()
			{
				Child = Subsystem->CreateEntity(
					verse::entity::StaticClass(), FTransform::Identity, TEXT("TemplateChild"), Root);
			});
			ExpectNoException();
			if (!Child.Entity)
			{
				return;
			}

			// A template child's archetype is a plain class default, not another prefab's subobject, so
			// the inherited-member guard has to let this through.
			const FString NewName = FString::Printf(
				TEXT("TemplateRenamed%s"), *FGuid::NewGuid().ToString(EGuidFormats::Short));

			FEntityInfo Result;
			RaisedErrors->CaptureErrorsIn([this, &Result, &Child, &NewName]() { Result = Subsystem->RenameEntity(Child.Entity, NewName); });
			ExpectNoException();
			TestTrue(TEXT("The reported name starts with the requested name"), Result.DisplayName.StartsWith(NewName));
		});

		It(TEXT("Refuses a class-default entity that is not a prefab template"), [this]()
		{
			// The editability guard admits a prefab's template hierarchy and nothing else: a native
			// verse::entity CDO is still process-wide class state.
			UBaseEntity* DefaultEntity = Cast<UBaseEntity>(verse::entity::StaticClass()->GetDefaultObject());
			if (!DefaultEntity)
			{
				return;
			}
			RaisedErrors->CaptureErrorsIn([this, DefaultEntity]()
			{
				Subsystem->CreateEntity(
					verse::entity::StaticClass(), FTransform::Identity, TEXT("Rejected"), DefaultEntity);
			});
			ExpectExceptionContains(TEXT("class-default"));
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
