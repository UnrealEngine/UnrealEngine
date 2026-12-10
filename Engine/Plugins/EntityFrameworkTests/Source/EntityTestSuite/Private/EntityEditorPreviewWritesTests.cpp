// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityEditorPreviewWrites.h"
#include "EntityMassHelper.h"
#include "EntityTestUtils.h"
#include "ExecutionManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "LevelEntity.h"
#include "Mass/EntityView.h"
#include "MassCommonFragments.h"
#include "Misc/ITransaction.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "SphereLightEntityComponent.h"
#include "TransformEntityComponent.h"
#include "UObject/OverridableManager.h"
#include "UObject/Package.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/UObjectHash.h"

namespace UE::EntityEditorPreviewWritesTests
{
	static const FTransform ParentStart(FQuat::Identity, FVector(100.0, 0.0, 0.0));
	static const FTransform ChildLocal(FQuat::Identity, FVector(0.0, 50.0, 0.0));
	static const FTransform ParentMoved(FQuat(FVector::UpVector, UE_HALF_PI), FVector(300.0, 200.0, 10.0));
}

BEGIN_DEFINE_SPEC(FEntityEditorPreviewWritesSpec,
	"SceneGraph.EditorPreviewWrites",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<FEntityTestHelpers::FEntityTestContext> TestContext;
	UWorld* World = nullptr;
	UPackage* WorldPackage = nullptr;
	verse::entity* LevelRoot = nullptr;
	verse::entity* Parent = nullptr;
	verse::entity* Child = nullptr;
	verse::transform_component* ParentTransform = nullptr;
	verse::transform_component* ChildTransform = nullptr;
	TOptional<bool> PreviousCreateMassEntity;

	verse::entity* CreateEntityUnder(verse::entity* InParent, const TCHAR* Name, const FTransform& Local)
	{
		UE::SceneGraphUtil::FCreateEntityParams Params(World, verse::entity::StaticClass());
		Params.EntityName = Name;
		Params.ParentEntity = InParent;
		Params.InitialTransform = Local;
		return UE::SceneGraphUtil::CreateEntity(Params);
	}

	/** Packages a save would write: the world's own and every external entity package under it. */
	bool IsAnyWorldPackageDirty() const
	{
		if (WorldPackage->IsDirty())
		{
			return true;
		}
		bool bDirty = false;
		ForEachObjectWithOuter(LevelRoot, [&bDirty](UObject* Object)
		{
			if (UPackage* External = Object->GetExternalPackage())
			{
				bDirty = bDirty || External->IsDirty();
			}
		}, EGetObjectsFlags::IncludeNestedObjects);
		return bDirty;
	}

	void CleanAllPackages()
	{
		WorldPackage->SetDirtyFlag(false);
		ForEachObjectWithOuter(LevelRoot, [](UObject* Object)
		{
			if (UPackage* External = Object->GetExternalPackage())
			{
				External->SetDirtyFlag(false);
			}
		}, EGetObjectsFlags::IncludeNestedObjects);
	}
END_DEFINE_SPEC(FEntityEditorPreviewWritesSpec)

void FEntityEditorPreviewWritesSpec::Define()
{
	using namespace UE::EntityEditorPreviewWritesTests;
	using UE::SceneGraphUtil::FScopedEditorPreviewWrites;

	// Inline entities, and entities stored as external files the way a World Partition level keeps them
	Describe({ "Inline", "ExternalPackages" }, [this](int32 Iteration)
	{
		BeforeEach([this, Iteration]()
		{
			if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.CreateMassEntity")))
			{
				PreviousCreateMassEntity = CVar->GetBool();
				CVar->Set(true, ECVF_SetByCode);
			}

			TestContext = MakeUnique<FEntityTestHelpers::FEntityTestContext>(EWorldType::Editor, /*bSetAsGWorld*/ false, /*bBeginPlay*/ false);
			World = TestContext->TestWorld;
			WorldPackage = World->GetPackage();
			// A transient package is never dirtied, so the test world's package stands in for a saved map while the test runs
			WorldPackage->ClearFlags(RF_Transient);

			LevelRoot = ALevelEntity::GetOrCreateLevelEntityActor(World->PersistentLevel)->GetLevelEntity();
			if (Iteration == 1)
			{
				UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(LevelRoot, true);
			}
			Parent = CreateEntityUnder(LevelRoot, TEXT("Parent"), ParentStart);
			if (Iteration == 1 && Parent)
			{
				// So the spawn and move tests add entities to a parent whose children are external files, and move one out of it
				UE::SceneGraphUtil::SetOwnedEntitiesAsExternalFiles(Parent, true);
			}
			Child =CreateEntityUnder(Parent, TEXT("Child"), ChildLocal);
			ParentTransform = Parent ? Parent->GetComponentByType<verse::transform_component>() : nullptr;
			ChildTransform = Child ? Child->GetComponentByType<verse::transform_component>() : nullptr;
			FExecutionManager::Get().Execute(0.f);
			CleanAllPackages();
		});

		AfterEach([this]()
		{
			GEditor->ResetTransaction(FText::FromString(TEXT("EditorPreviewWrites teardown")));
			CleanAllPackages();
			WorldPackage->SetFlags(RF_Transient);
			TestContext.Reset();
			World = nullptr;
			WorldPackage = nullptr;
			LevelRoot = Parent = Child = nullptr;
			ParentTransform = ChildTransform = nullptr;
			if (PreviousCreateMassEntity.IsSet())
			{
				IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.CreateMassEntity"))->Set(*PreviousCreateMassEntity, ECVF_SetByCode);
				PreviousCreateMassEntity.Reset();
			}
		});

		It("Setup gives a parent and a child with transforms in a clean package", [this]()
		{
			TestNotNull(TEXT("Parent transform"), ParentTransform);
			TestNotNull(TEXT("Child transform"), ChildTransform);
			TestFalse(TEXT("Packages are clean"), IsAnyWorldPackageDirty());
			TestTrue(TEXT("Entities are authoring data outside a scope"), UE::SceneGraphUtil::IsAuthoringEntityData(Parent));
		});

		It("A local transform write inside the scope moves the entity and its child, and dirties and records nothing", [this]()
		{
			if (!TestNotNull(TEXT("Parent transform"), ParentTransform) || !TestNotNull(TEXT("Child transform"), ChildTransform))
			{
				return;
			}
			GEditor->BeginTransaction(FText::FromString(TEXT("Person's open transaction")));
			ITransaction* const PersonUndo = GUndo;
			{
				// As a preview does: it keeps its writes out of a transaction a person has open
				TGuardValue<ITransaction*> DetachUndo(GUndo, nullptr);
				FScopedEditorPreviewWrites Scope(World);
				TestFalse(TEXT("Not authoring data inside the scope"), UE::SceneGraphUtil::IsAuthoringEntityData(Parent));
				UE::SceneGraphAPI::SetLocalTransformOnComponent(ParentTransform, ParentMoved);
			}
			TestEqual(TEXT("GUndo is the person's transaction again"), GUndo, PersonUndo);
			TestTrue(TEXT("Parent local transform"), ParentTransform->GetLocalFTransform().Equals(ParentMoved));
			TestTrue(TEXT("Parent global transform"), ParentTransform->GetGlobalFTransform().Equals(ParentMoved));
			TestTrue(TEXT("Child follows its parent"), ChildTransform->GetGlobalFTransform().Equals(ChildLocal * ParentMoved));
			TestFalse(TEXT("No package is dirty"), IsAnyWorldPackageDirty());
			TestFalse(TEXT("The open transaction did not record the parent"), GUndo->ContainsObject(ParentTransform));
			TestFalse(TEXT("The open transaction did not record the child"), GUndo->ContainsObject(ChildTransform));
			GEditor->CancelTransaction(0);

			FExecutionManager::Get().Execute(0.f);
			World->SendAllEndOfFrameUpdates();
			const FMassEntityView View = UE::SceneGraphAPI::Mass::GetEntityView(Parent);
			if (View.IsValid())
			{
				const FTransformFragment* Fragment = View.GetFragmentDataPtr<FTransformFragment>();
				if (TestNotNull(TEXT("The Mass entity has a transform"), Fragment))
				{
					TestTrue(TEXT("The Mass transform the scene draws from moved"), Fragment->GetTransform().GetLocation().Equals(ParentMoved.GetLocation()));
				}
			}
			else
			{
				AddInfo(TEXT("The parent has no Mass entity in this world, so only the transform component is checked"));
			}
		});

		It("A local transform write outside the scope stays an authoring edit", [this]()
		{
			if (!TestNotNull(TEXT("Parent transform"), ParentTransform))
			{
				return;
			}
			GEditor->BeginTransaction(FText::FromString(TEXT("Person's edit")));
			UE::SceneGraphAPI::SetLocalTransformOnComponent(ParentTransform, ParentMoved);
			TestTrue(TEXT("The transaction recorded the parent"), GUndo->ContainsObject(ParentTransform));
			GEditor->EndTransaction();
			TestTrue(TEXT("Parent local transform"), ParentTransform->GetLocalFTransform().Equals(ParentMoved));
			TestTrue(TEXT("Child follows its parent"), ChildTransform->GetGlobalFTransform().Equals(ChildLocal * ParentMoved));
			TestTrue(TEXT("The edit dirties the level"), IsAnyWorldPackageDirty());
		});

		It("Global transform writes and the edit-complete notice inside the scope dirty nothing", [this]()
		{
			if (!TestNotNull(TEXT("Parent transform"), ParentTransform))
			{
				return;
			}
			{
				FScopedEditorPreviewWrites Scope(World);
				UE::SceneGraphAPI::SetGlobalTransformOnComponent(ParentTransform, ParentMoved);
				UE::SceneGraphAPI::NotifyTransformEditComplete(ParentTransform);
				UE::SceneGraphAPI::SetGlobalTransformOnComponentDirect(ChildTransform, ParentStart);
			}
			TestTrue(TEXT("Parent global transform"), ParentTransform->GetGlobalFTransform().Equals(ParentMoved));
			TestFalse(TEXT("No package is dirty"), IsAnyWorldPackageDirty());
		});

		It("A Verse property write inside the scope changes the value and records no override", [this]()
		{
			verse::sphere_light_component* Light = Parent ? Parent->GetOrCreateComponentByType<verse::sphere_light_component>() : nullptr;
			if (!TestNotNull(TEXT("Sphere light"), Light))
			{
				return;
			}
			FOverridableManager::Get().Enable(Light);
			CleanAllPackages();
			const FProperty* IntensityProperty = Light->GetClass()->FindPropertyByName(TEXT("_Intensity"));
			if (!IntensityProperty)
			{
				for (TFieldIterator<FProperty> It(Light->GetClass()); It; ++It)
				{
					if (It->GetName().Contains(TEXT("Intensity")))
					{
						IntensityProperty = *It;
						break;
					}
				}
			}
			if (!TestNotNull(TEXT("Intensity property"), IntensityProperty))
			{
				return;
			}
			const FPropertyVisitorPath Path{FPropertyVisitorInfo(IntensityProperty)};
			const double Authored = Light->GetIntensity(Eaccessor{});
			{
				FScopedEditorPreviewWrites Scope(World);
				Light->SetIntensity(Eaccessor{}, Authored + 1000.0);
			}
			TestEqual(TEXT("The value changed"), Light->GetIntensity(Eaccessor{}), Authored + 1000.0);
			TestEqual(TEXT("No override recorded inside the scope"),
				FOverridableManager::Get().GetOverriddenPropertyOperation(Light, Path), EOverriddenPropertyOperation::None);
			TestFalse(TEXT("No package is dirty"), IsAnyWorldPackageDirty());

			Light->SetIntensity(Eaccessor{}, Authored + 2000.0);
			TestNotEqual(TEXT("The same write outside the scope records an override"),
				FOverridableManager::Get().GetOverriddenPropertyOperation(Light, Path), EOverriddenPropertyOperation::None);
		});

		It("An entity spawned inside the scope gets no external package, and adding and removing it dirties nothing", [this]()
		{
			if (!TestNotNull(TEXT("Parent"), Parent))
			{
				return;
			}
			verse::entity* Spawned = nullptr;
			{
				FScopedEditorPreviewWrites Scope(World);
				Spawned = UE::SceneGraphAPI::CreateEntity(Parent, verse::entity::StaticClass(), TEXT("Spawned"));
				UE::SceneGraphAPI::AddTransformComponent(Spawned, &ChildLocal);
				Spawned->GetOrCreateComponentByType<verse::sphere_light_component>();
			}
			TestEqual(TEXT("The spawn is under its parent"), Spawned->GetParentNative(), Parent);
			TestFalse(TEXT("The spawn has no external package"), Spawned->IsPackageExternal());
			TestTrue(TEXT("The spawn is placed"), UE::SceneGraphAPI::GetGlobalFTransform(Spawned).Equals(ChildLocal * ParentStart));
			TestFalse(TEXT("No package is dirty after the spawn"), IsAnyWorldPackageDirty());
			{
				FScopedEditorPreviewWrites Scope(World);
				TestTrue(TEXT("The spawn is removed"), UE::SceneGraphAPI::RemoveOwnedEntity(Parent, Spawned));
			}
			TestNotEqual(TEXT("The spawn left its parent"), Spawned->GetParentNative(), Parent);
			TestFalse(TEXT("No package is dirty after the removal"), IsAnyWorldPackageDirty());
		});

		It("An entity added outside the scope dirties the level", [this]()
		{
			verse::entity* Added = CreateEntityUnder(Parent, TEXT("Authored"), ChildLocal);
			if (!TestNotNull(TEXT("Added"), Added))
			{
				return;
			}
			TestTrue(TEXT("The level is dirty"), IsAnyWorldPackageDirty());
		});

		It("Moving an authored entity to another parent and back inside the scope keeps the hierarchy and packages as authored", [this]()
		{
			verse::entity* Other = CreateEntityUnder(LevelRoot, TEXT("Other"), FTransform::Identity);
			if (!TestNotNull(TEXT("Other"), Other) || !TestNotNull(TEXT("Child"), Child))
			{
				return;
			}
			UPackage* const ChildPackage = Child->GetPackage();
			CleanAllPackages();
			{
				FScopedEditorPreviewWrites Scope(World);
				TestTrue(TEXT("Moved to the other parent"), UE::SceneGraphAPI::AddEntity(Other, Child));
			}
			TestEqual(TEXT("The child is under the other parent"), Child->GetParentNative(), Other);
			TestFalse(TEXT("No package is dirty after the move"), IsAnyWorldPackageDirty());
			{
				FScopedEditorPreviewWrites Scope(World);
				TestTrue(TEXT("Moved back"), UE::SceneGraphAPI::AddEntity(Parent, Child));
			}
			TestEqual(TEXT("The child is back under its parent"), Child->GetParentNative(), Parent);
			TestEqual(TEXT("The child keeps its package"), Child->GetPackage(), ChildPackage);
			TestFalse(TEXT("No package is dirty after the move back"), IsAnyWorldPackageDirty());

			// An authoring edit afterwards still finds the parent cache in step with the outer
			UE::SceneGraphAPI::SetLocalTransformOnComponent(ChildTransform, ParentStart);
			TestTrue(TEXT("Authoring after the preview still dirties"), IsAnyWorldPackageDirty());
		});

		It("Modify called directly inside the scope dirties no package, also inside a transaction", [this]()
		{
			if (!TestNotNull(TEXT("Parent"), Parent) || !TestNotNull(TEXT("Child"), Child))
			{
				return;
			}
			{
				FScopedEditorPreviewWrites Scope(World);
				Parent->Modify();
				Child->Modify(/*bAlwaysMarkDirty*/true);
			}
			TestFalse(TEXT("No package is dirty after Modify inside the scope"), IsAnyWorldPackageDirty());
			{
				FScopedTransaction Transaction(FText::FromString(TEXT("EditorPreviewWrites Modify")));
				FScopedEditorPreviewWrites Scope(World);
				Parent->Modify();
			}
			TestFalse(TEXT("No package is dirty after Modify inside the scope and a transaction"), IsAnyWorldPackageDirty());

			Parent->Modify();
			TestTrue(TEXT("Modify outside the scope dirties the package"), IsAnyWorldPackageDirty());
		});

		It("The scope covers only its world and only while it is open", [this]()
		{
			if (!TestNotNull(TEXT("Parent transform"), ParentTransform))
			{
				return;
			}
			FEntityTestHelpers::FEntityTestContext OtherContext(EWorldType::Editor, false, false);
			verse::entity* OtherRoot = ALevelEntity::GetOrCreateLevelEntityActor(OtherContext.TestWorld->PersistentLevel)->GetLevelEntity();
			{
				FScopedEditorPreviewWrites Scope(World);
				TestTrue(TEXT("Inside for its world"), UE::SceneGraphUtil::IsInEditorPreviewWrites(Parent));
				TestFalse(TEXT("Its entities are not authoring data"), UE::SceneGraphUtil::IsAuthoringEntityData(Parent));
				TestTrue(TEXT("Its entities are still in an editor world"), UE::SceneGraphUtil::IsEntityInEditorWorld(Parent));
				TestTrue(TEXT("Its components are still in an editor world"), UE::SceneGraphUtil::IsEntityInEditorWorld(ParentTransform));
				TestFalse(TEXT("Not for another world"), UE::SceneGraphUtil::IsInEditorPreviewWrites(OtherRoot));
				TestTrue(TEXT("Another world's entities stay authoring data"), UE::SceneGraphUtil::IsAuthoringEntityData(OtherRoot));
				{
					FScopedEditorPreviewWrites Nested(World);
					TestTrue(TEXT("Nested scope"), UE::SceneGraphUtil::IsInEditorPreviewWrites(Parent));
				}
				TestTrue(TEXT("Still inside after the nested scope ends"), UE::SceneGraphUtil::IsInEditorPreviewWrites(Parent));
			}
			TestFalse(TEXT("Outside after the scope"), UE::SceneGraphUtil::IsInEditorPreviewWrites(Parent));
			TestTrue(TEXT("Authoring data again"), UE::SceneGraphUtil::IsAuthoringEntityData(Parent));
		});

		It("An entity not yet in the scene counts with the world that owns its level", [this]()
		{
			FEntityTestHelpers::FEntityTestContext OtherContext(EWorldType::Editor, false, false);
			UWorld* OtherWorld = OtherContext.TestWorld;
			ALevelEntity* OtherLevelActor = ALevelEntity::GetOrCreateLevelEntityActor(OtherWorld->PersistentLevel);
			verse::entity* Unplaced = NewObject<verse::entity>(OtherLevelActor, NAME_None, RF_Transient);
			// The other world's level stands in for a streamed level that the scoped world owns
			TGuardValue<TObjectPtr<UWorld>> OwningWorld(OtherWorld->PersistentLevel->OwningWorld, World);
			FScopedEditorPreviewWrites Scope(World);
			TestNull(TEXT("The entity has no world of its own"), Unplaced->GetWorld());
			TestTrue(TEXT("It counts with the world that owns its level"), UE::SceneGraphUtil::IsInEditorPreviewWrites(Unplaced));
		});
	});

	Describe("Cost", [this]()
	{
		It("Times transform writes on 384 entities with and without the scope", [this]()
		{
			constexpr int32 NumEntities = 384;
			constexpr int32 NumFrames = 10;
			FEntityTestHelpers::FEntityTestContext Context(EWorldType::Editor, false, false);
			UWorld* CostWorld = Context.TestWorld;
			verse::entity* Root = ALevelEntity::GetOrCreateLevelEntityActor(CostWorld->PersistentLevel)->GetLevelEntity();
			TArray<verse::transform_component*> Transforms;
			Transforms.Reserve(NumEntities);
			for (int32 Index = 0; Index < NumEntities; ++Index)
			{
				UE::SceneGraphUtil::FCreateEntityParams Params(CostWorld, verse::entity::StaticClass());
				Params.ParentEntity = Root;
				Params.InitialTransform = FTransform(FVector(Index * 10.0, 0.0, 0.0));
				verse::entity* Entity = UE::SceneGraphUtil::CreateEntity(Params);
				if (verse::transform_component* Transform = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr)
				{
					Transforms.Add(Transform);
				}
			}
			if (!TestEqual(TEXT("Every entity has a transform"), Transforms.Num(), NumEntities))
			{
				return;
			}
			auto WriteFrames = [&Transforms](int32 FirstFrame)
			{
				const double Start = FPlatformTime::Seconds();
				for (int32 Frame = FirstFrame; Frame < FirstFrame + NumFrames; ++Frame)
				{
					for (int32 Index = 0; Index < Transforms.Num(); ++Index)
					{
						UE::SceneGraphAPI::SetLocalTransformOnComponent(Transforms[Index], FTransform(FVector(Index * 10.0, Frame * 1.0, 0.0)));
					}
				}
				return FPlatformTime::Seconds() - Start;
			};
			// One warm-up frame each way, then the measured frames
			WriteFrames(1000);
			const double Authoring = WriteFrames(0);
			double Preview = 0.0;
			{
				FScopedEditorPreviewWrites Scope(CostWorld);
				WriteFrames(2000);
				Preview = WriteFrames(100);
			}
			const int32 NumWrites = NumEntities * NumFrames;
			AddInfo(FString::Printf(TEXT("EditorPreviewWritesCost: %d writes (%d entities x %d frames). Authoring path %.3f ms total, %.2f us per write, %.3f ms per frame. Preview scope %.3f ms total, %.2f us per write, %.3f ms per frame. Ratio %.1fx."),
				NumWrites, NumEntities, NumFrames,
				Authoring * 1000.0, Authoring * 1e6 / NumWrites, Authoring * 1000.0 / NumFrames,
				Preview * 1000.0, Preview * 1e6 / NumWrites, Preview * 1000.0 / NumFrames,
				Preview > 0.0 ? Authoring / Preview : 0.0));
			GEditor->ResetTransaction(FText::FromString(TEXT("EditorPreviewWrites cost teardown")));
			CostWorld->GetPackage()->SetDirtyFlag(false);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
