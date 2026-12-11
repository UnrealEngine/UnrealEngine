// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "HAL/IConsoleManager.h"
#include "IAssetTools.h"
#include "Math/Rotator.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "SceneGraph/SceneGraphEditorSubsystem.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "ScopedTransaction.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Tests/SceneGraphEditorSubsystemTestUtils.h"
#include "UObject/Package.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SceneGraphDuplicateEntityTests
{
	// A folder of the project's own, resolved by the subsystem. Nothing here is ever saved.
	const FString ScratchFolder = TEXT("SceneGraphDuplicateEntitySpec");
}

BEGIN_DEFINE_SPEC(
	FSceneGraphDuplicateEntitySpec,
	TEXT("AIAssistant.Toolsets.SceneGraph.DuplicateEntity"),
	UE::SceneGraphEditorSubsystem::Tests::TestFlags)

	// A closed prefab whose root has a child with a grandchild.
	bool CreateScratchPrefab()
	{
		const FString AssetName = FString::Printf(TEXT("SceneGraphDuplicateEntitySpec_%s"), *RunId);
		RaisedErrors->CaptureErrorsIn([this, &AssetName]()
		{
			const FSceneGraphPrefabInfo Info = Subsystem->CreatePrefab(UE::SceneGraphDuplicateEntityTests::ScratchFolder, AssetName);
			if (!Info.Prefab)
			{
				return;
			}
			ScratchPrefab = Info;
			PrefabChild = Cast<verse::entity>(Subsystem->CreateEntity(
				verse::entity::StaticClass(), FTransform(FVector(100.0, 0.0, 0.0)), TEXT("Child"), ScratchPrefab.RootEntity).Entity);
			if (!PrefabChild)
			{
				return;
			}
			PrefabGrandchild = Cast<verse::entity>(Subsystem->CreateEntity(
				verse::entity::StaticClass(), FTransform(FVector(100.0, 50.0, 0.0)), TEXT("Grandchild"), PrefabChild).Entity);
		});
		return TestNotNull(TEXT("Prefab child"), PrefabChild) && TestNotNull(TEXT("Prefab grandchild"), PrefabGrandchild);
	}

	verse::entity* CreateLevelEntity(const TCHAR* Label, TSubclassOf<UBaseEntity> EntityClass, verse::entity* Parent = nullptr)
	{
		verse::entity* Entity = nullptr;
		RaisedErrors->CaptureErrorsIn([this, &Entity, Label, &EntityClass, Parent]()
		{
			Entity = Cast<verse::entity>(Subsystem->CreateEntity(
				EntityClass, FTransform::Identity, FString::Printf(TEXT("SceneGraphDuplicateEntitySpec_%s_%s"), Label, *RunId), Parent).Entity);
		});
		if (Entity && !Parent)
		{
			LevelRoots.Add(Entity);
		}
		return Entity;
	}

	TArray<verse::entity*> GetChildren(verse::entity* Entity)
	{
		TArray<verse::entity*> Children;
		FForEachEntityHelper::ForEachEntity(TNotNull<verse::entity*>(Entity), [&Children](verse::entity* Child)
		{
			Children.Add(Child);
			return true;
		});
		return Children;
	}

	int32 GetUndoQueueLength() const
	{
		return GEditor && GEditor->Trans ? GEditor->Trans->GetQueueLength() : 0;
	}

	void ExpectNoException()
	{
		check(RaisedErrors.IsValid());
		TestEqual(TEXT("Error"), *RaisedErrors->GetErrors(), TEXT(""));
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
	}

	void ExpectRaise(const FString& ErrorMessage, TFunctionRef<void()> Call)
	{
		check(RaisedErrors.IsValid());
		AddExpectedMessagePlain(ErrorMessage, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		RaisedErrors->CaptureErrorsIn(Call);
		const FString Raised = RaisedErrors->GetErrors();
		TestTrue(*FString::Printf(TEXT("Error '%s' contains '%s'"), *Raised, *ErrorMessage), Raised.Contains(ErrorMessage));
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
	}

	FSceneGraphEntityInfo DuplicateThroughSubsystem(verse::entity* Entity)
	{
		FSceneGraphEntityInfo Copy;
		RaisedErrors->CaptureErrorsIn([this, &Copy, Entity]() { Copy = Subsystem->DuplicateEntity(Entity); });
		ExpectNoException();
		return Copy;
	}

private:
	TUniquePtr<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors> RaisedErrors;
	TUniquePtr<UE::SceneGraphEditorSubsystem::Tests::FScopedLevelDirtyFlag> LevelDirtyFlag;
	USceneGraphEditorSubsystem* Subsystem = nullptr;
	FSceneGraphPrefabInfo ScratchPrefab;
	verse::entity* PrefabChild = nullptr;
	verse::entity* PrefabGrandchild = nullptr;
	TArray<verse::entity*> LevelRoots;
	FString RunId;

END_DEFINE_SPEC(FSceneGraphDuplicateEntitySpec)

void FSceneGraphDuplicateEntitySpec::Define()
{
	BeforeEach([this]()
	{
		Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
		check(Subsystem);
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
		LevelDirtyFlag = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FScopedLevelDirtyFlag>();
		RunId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	});

	AfterEach([this]()
	{
		RaisedErrors->CaptureErrorsIn([this]()
		{
			for (verse::entity* Root : LevelRoots)
			{
				Subsystem->DeleteEntity(Root);
			}
		});
		LevelRoots.Reset();
		LevelDirtyFlag.Reset();
		if (ScratchPrefab.Prefab)
		{
			// The asset was never saved: let it be collected without prompting a save.
			ScratchPrefab.Prefab->ClearFlags(RF_Public | RF_Standalone);
			ScratchPrefab.Prefab->GetPackage()->SetDirtyFlag(false);
		}
		ScratchPrefab = FSceneGraphPrefabInfo();
		PrefabChild = nullptr;
		PrefabGrandchild = nullptr;
		TestEqual(TEXT("Raised errors"), RaisedErrors->GetErrors(), FString());
		RaisedErrors.Reset();
	});

	Describe(TEXT("CanDuplicateEntity"), [this]()
	{
		It(TEXT("Refuses a level's root entity"), [this]()
		{
			verse::entity* Entity = CreateLevelEntity(TEXT("Entity"), verse::entity::StaticClass());
			verse::entity* LevelRoot = Entity ? Entity->GetParentNative() : nullptr;
			if (!TestNotNull(TEXT("Level root"), LevelRoot))
			{
				return;
			}

			FText Error;
			TestFalse(TEXT("Can duplicate"), UE::SceneGraphUtil::CanDuplicateEntity(LevelRoot, &Error));
			TestFalse(TEXT("Reason given"), Error.IsEmpty());
		});

		It(TEXT("Refuses a prefab's root entity"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}

			TestFalse(TEXT("Can duplicate"), UE::SceneGraphUtil::CanDuplicateEntity(CastChecked<verse::entity>(ScratchPrefab.RootEntity)));
		});

		It(TEXT("Refuses an entity inherited from a prefab instance, and accepts the instance's root"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}
			// Recompiling reinstances the generated class, so the prefab is re-read rather than the pre-compile handles being reused.
			FSceneGraphPrefabInfo Compiled;
			RaisedErrors->CaptureErrorsIn([this, &Compiled]()
			{
				Subsystem->ApplyPrefabEdits(ScratchPrefab.Prefab);
				Compiled = Subsystem->GetPrefab(ScratchPrefab.Prefab);
			});
			PrefabChild = nullptr;
			PrefabGrandchild = nullptr;
			if (!TestNotNull(TEXT("Compiled prefab"), Compiled.GeneratedClass.Get()))
			{
				return;
			}
			verse::entity* Instance = CreateLevelEntity(TEXT("Instance"), Compiled.GeneratedClass);
			if (!TestNotNull(TEXT("Instance"), Instance))
			{
				return;
			}
			const TArray<verse::entity*> InheritedChildren = GetChildren(Instance);
			if (!TestEqual(TEXT("Inherited children"), InheritedChildren.Num(), 1))
			{
				return;
			}

			TestFalse(TEXT("Can duplicate the inherited child"), UE::SceneGraphUtil::CanDuplicateEntity(InheritedChildren[0]));
			TestTrue(TEXT("Can duplicate the instance's root"), UE::SceneGraphUtil::CanDuplicateEntity(Instance));
		});

		It(TEXT("Accepts a child of a closed prefab"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}

			TestTrue(TEXT("Can duplicate"), UE::SceneGraphUtil::CanDuplicateEntity(PrefabChild));
			TestTrue(TEXT("Can duplicate from the editor"), UE::SceneGraphEditorUtil::CanDuplicateEntity(PrefabChild));
		});

		It(TEXT("Refuses, from the editor, an entity whose package is not writable"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}

			// UEFN narrows the writable folders to the open project's own, but a plain editor narrows none, so the spec locks one.
			const FName PermissionOwner("SceneGraphDuplicateEntitySpec");
			IAssetTools::Get().GetWritableFolderPermissionList()->AddDenyListItem(
				PermissionOwner, FPackageName::GetLongPackagePath(ScratchPrefab.Prefab->GetPackage()->GetName()));
			ON_SCOPE_EXIT
			{
				IAssetTools::Get().GetWritableFolderPermissionList()->UnregisterOwner(PermissionOwner);
			};

			FText Error;
			TestFalse(TEXT("Can duplicate from the editor"), UE::SceneGraphEditorUtil::CanDuplicateEntity(PrefabChild, &Error));
			TestFalse(TEXT("Reason given"), Error.IsEmpty());
			TestTrue(TEXT("Can duplicate"), UE::SceneGraphUtil::CanDuplicateEntity(PrefabChild));
		});
	});

	Describe(TEXT("DuplicateEntity"), [this]()
	{
		It(TEXT("Duplicates a closed prefab's child and its descendants under the same parent"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}

			verse::entity* Copy = UE::SceneGraphUtil::DuplicateEntity(PrefabChild);
			if (!TestNotNull(TEXT("Copy"), Copy))
			{
				return;
			}

			TestTrue(TEXT("Copy is a new entity"), Copy != PrefabChild);
			TestTrue(TEXT("Copy has its own name"), Copy->GetFName() != PrefabChild->GetFName());
			TestTrue(TEXT("Copy is under the prefab root"), Copy->GetParentNative() == ScratchPrefab.RootEntity);
			const TArray<verse::entity*> CopiedChildren = GetChildren(Copy);
			if (TestEqual(TEXT("Copied children"), CopiedChildren.Num(), 1))
			{
				TestTrue(TEXT("Grandchild is a new entity"), CopiedChildren[0] != PrefabGrandchild);
				TestTrue(TEXT("Grandchild is under the copy"), CopiedChildren[0]->GetParentNative() == Copy);
			}
		});

		It(TEXT("Is undone in one step"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}
			verse::entity* PrefabRoot = CastChecked<verse::entity>(ScratchPrefab.RootEntity);

			const int32 QueueLength = GetUndoQueueLength();
			{
				const FScopedTransaction Transaction(INVTEXT("Duplicate Entity"));
				UE::SceneGraphUtil::DuplicateEntity(PrefabChild);
			}
			if (!TestEqual(TEXT("Transactions"), GetUndoQueueLength(), QueueLength + 1))
			{
				return;
			}

			GEditor->UndoTransaction();

			const TArray<verse::entity*> RootChildren = GetChildren(PrefabRoot);
			TestTrue(TEXT("Only the source is left under the prefab root"), RootChildren.Num() == 1 && RootChildren[0] == PrefabChild);
		});

		It(TEXT("Duplicates a closed prefab's grandchild under the same parent, and is undone in one step"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}
			verse::entity* PrefabRoot = CastChecked<verse::entity>(ScratchPrefab.RootEntity);

			const int32 QueueLength = GetUndoQueueLength();
			verse::entity* Copy = nullptr;
			{
				const FScopedTransaction Transaction(INVTEXT("Duplicate Entity"));
				Copy = UE::SceneGraphUtil::DuplicateEntity(PrefabGrandchild);
			}
			if (!TestNotNull(TEXT("Copy"), Copy))
			{
				return;
			}
			TestTrue(TEXT("Copy is under the source's parent"), Copy->GetParentNative() == PrefabChild);
			if (!TestEqual(TEXT("Transactions"), GetUndoQueueLength(), QueueLength + 1))
			{
				return;
			}

			GEditor->UndoTransaction();

			const TArray<verse::entity*> ChildChildren = GetChildren(PrefabChild);
			TestTrue(TEXT("Only the source is left under the prefab child"), ChildChildren.Num() == 1 && ChildChildren[0] == PrefabGrandchild);
			const TArray<verse::entity*> RootChildren = GetChildren(PrefabRoot);
			TestTrue(TEXT("The prefab root keeps its child"), RootChildren.Num() == 1 && RootChildren[0] == PrefabChild);
		});

		It(TEXT("Reaches placed instances once the prefab is recompiled"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}
			UE::SceneGraphUtil::DuplicateEntity(PrefabChild);

			FSceneGraphPrefabInfo Compiled;
			RaisedErrors->CaptureErrorsIn([this, &Compiled]()
			{
				Subsystem->ApplyPrefabEdits(ScratchPrefab.Prefab);
				Compiled = Subsystem->GetPrefab(ScratchPrefab.Prefab);
			});
			PrefabChild = nullptr;
			PrefabGrandchild = nullptr;
			if (!TestNotNull(TEXT("Compiled prefab"), Compiled.GeneratedClass.Get()))
			{
				return;
			}
			verse::entity* Instance = CreateLevelEntity(TEXT("Instance"), Compiled.GeneratedClass);
			if (!TestNotNull(TEXT("Instance"), Instance))
			{
				return;
			}

			const TArray<verse::entity*> InheritedChildren = GetChildren(Instance);
			if (TestEqual(TEXT("Inherited children"), InheritedChildren.Num(), 2))
			{
				for (verse::entity* InheritedChild : InheritedChildren)
				{
					TestEqual(TEXT("Inherited grandchildren"), GetChildren(InheritedChild).Num(), 1);
				}
			}
		});

		It(TEXT("Duplicates a level entity under the same parent"), [this]()
		{
			verse::entity* Parent = CreateLevelEntity(TEXT("Parent"), verse::entity::StaticClass());
			verse::entity* Child = Parent ? CreateLevelEntity(TEXT("Child"), verse::entity::StaticClass(), Parent) : nullptr;
			if (!TestNotNull(TEXT("Child"), Child))
			{
				return;
			}

			verse::entity* Copy = UE::SceneGraphUtil::DuplicateEntity(Child);
			if (!TestNotNull(TEXT("Copy"), Copy))
			{
				return;
			}

			TestTrue(TEXT("Copy is a new entity"), Copy != Child);
			TestTrue(TEXT("Copy is under the same parent"), Copy->GetParentNative() == Parent);
		});

		It(TEXT("Keeps the names of a nested prefab instance's inherited children"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}
			FSceneGraphPrefabInfo Nested;
			verse::entity* NestedInstance = nullptr;
			RaisedErrors->CaptureErrorsIn([this, &Nested, &NestedInstance]()
			{
				Nested = Subsystem->CreatePrefab(UE::SceneGraphDuplicateEntityTests::ScratchFolder, FString::Printf(TEXT("SceneGraphDuplicateEntitySpec_Nested_%s"), *RunId));
				if (!Nested.Prefab)
				{
					return;
				}
				Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("NestedChild"), Nested.RootEntity);
				Subsystem->ApplyPrefabEdits(Nested.Prefab);
				Nested = Subsystem->GetPrefab(Nested.Prefab);
				NestedInstance = Cast<verse::entity>(Subsystem->CreateEntity(Nested.GeneratedClass, FTransform::Identity, TEXT("NestedInstance"), PrefabChild).Entity);
			});
			ON_SCOPE_EXIT
			{
				if (Nested.Prefab)
				{
					Nested.Prefab->ClearFlags(RF_Public | RF_Standalone);
					Nested.Prefab->GetPackage()->SetDirtyFlag(false);
				}
			};
			if (!TestNotNull(TEXT("Nested instance"), NestedInstance))
			{
				return;
			}
			const TArray<verse::entity*> InheritedChildren = GetChildren(NestedInstance);
			if (!TestEqual(TEXT("Inherited children"), InheritedChildren.Num(), 1))
			{
				return;
			}

			verse::entity* Copy = UE::SceneGraphUtil::DuplicateEntity(PrefabChild);
			if (!TestNotNull(TEXT("Copy"), Copy))
			{
				return;
			}
			verse::entity* CopiedInstance = nullptr;
			for (verse::entity* CopiedChild : GetChildren(Copy))
			{
				if (CopiedChild->IsA(Nested.GeneratedClass))
				{
					CopiedInstance = CopiedChild;
				}
			}
			if (!TestNotNull(TEXT("Copied nested instance"), CopiedInstance))
			{
				return;
			}
			const TArray<verse::entity*> CopiedInheritedChildren = GetChildren(CopiedInstance);
			if (TestEqual(TEXT("Copied inherited children"), CopiedInheritedChildren.Num(), 1))
			{
				TestTrue(TEXT("Inherited child keeps its name"), CopiedInheritedChildren[0]->GetFName() == InheritedChildren[0]->GetFName());
			}
		});

		It(TEXT("Returns null and logs the reason for an entity it refuses"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}

			AddExpectedErrorPlain(TEXT("Class default entities"), EAutomationExpectedErrorFlags::Contains, 1);
			TestNull(TEXT("Copy"), UE::SceneGraphUtil::DuplicateEntity(CastChecked<verse::entity>(ScratchPrefab.RootEntity)));
		});
	});

	Describe(TEXT("Subsystem verb"), [this]()
	{
		It(TEXT("Copies a level entity and its descendants under the same parent, at the same transform"), [this]()
		{
			// A rotated, scaled parent makes the transform checks meaningful.
			verse::entity* Parent = CreateLevelEntity(TEXT("Parent"), verse::entity::StaticClass());
			if (!TestNotNull(TEXT("Parent"), Parent))
			{
				return;
			}
			verse::entity* Source = nullptr;
			RaisedErrors->CaptureErrorsIn([this, Parent, &Source]()
			{
				Subsystem->SetEntityTransform(Parent, FTransform(FRotator(10.0, 30.0, 0.0), FVector(1000.0, 2000.0, 300.0), FVector(2.0)));
				// No trailing digits: the copy naming would read them as a suffix to increment.
				Source = Cast<verse::entity>(Subsystem->CreateEntity(verse::entity::StaticClass(),
					FTransform(FRotator(0.0, 15.0, 0.0), FVector(100.0, 50.0, 0.0)), TEXT("DupSource"), Parent, /*bWorldSpace=*/ false).Entity);
				if (Source)
				{
					Subsystem->CreateEntity(verse::entity::StaticClass(), FTransform::Identity, TEXT("DupChild"), Source);
				}
			});
			ExpectNoException();
			if (!TestNotNull(TEXT("Source"), Source))
			{
				return;
			}
			const TArray<UObject*> SelectionBefore = Subsystem->GetSelectedEntities();

			const FSceneGraphEntityInfo CopyInfo = DuplicateThroughSubsystem(Source);
			verse::entity* Copy = Cast<verse::entity>(CopyInfo.Entity);
			if (!TestNotNull(TEXT("Copy"), Copy))
			{
				return;
			}

			TestTrue(TEXT("Copy is a new entity"), Copy != Source);
			TestTrue(TEXT("Copy is under the same parent"), Copy->GetParentNative() == Parent);
			TestEqual(TEXT("Copy is named as the editor names copies"), CopyInfo.Name, FString(TEXT("DupSource2")));
			TestTrue(TEXT("Copy keeps the relative transform"),
				Subsystem->GetEntityTransform(Copy, /*bWorldSpace=*/ false).Equals(Subsystem->GetEntityTransform(Source, /*bWorldSpace=*/ false), 1.e-4));
			TestTrue(TEXT("Copy keeps the world transform"),
				Subsystem->GetEntityTransform(Copy).Equals(Subsystem->GetEntityTransform(Source), 1.e-4));
			TestEqual(TEXT("Copied children"), GetChildren(Copy).Num(), 1);
			TestEqual(TEXT("Source keeps its children"), GetChildren(Source).Num(), 1);
			TestTrue(TEXT("Selection is left as it is"), Subsystem->GetSelectedEntities() == SelectionBefore);
		});

		It(TEXT("Copies a closed prefab's child and its descendants under the prefab root"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}

			verse::entity* Copy = Cast<verse::entity>(DuplicateThroughSubsystem(PrefabChild).Entity);
			if (!TestNotNull(TEXT("Copy"), Copy))
			{
				return;
			}
			TestTrue(TEXT("Copy is a new entity"), Copy != PrefabChild);
			TestTrue(TEXT("Copy is under the prefab root"), Copy->GetParentNative() == ScratchPrefab.RootEntity);
			TestTrue(TEXT("Copy keeps the relative transform"),
				Subsystem->GetEntityTransform(Copy, /*bWorldSpace=*/ false).Equals(Subsystem->GetEntityTransform(PrefabChild, /*bWorldSpace=*/ false), 1.e-4));
			TestEqual(TEXT("Copied children"), GetChildren(Copy).Num(), 1);
		});

		It(TEXT("Keeps a placed prefab instance's copy an instance of the same prefab with its overrides, and refuses its inherited child"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}
			FSceneGraphPrefabInfo Compiled;
			RaisedErrors->CaptureErrorsIn([this, &Compiled]()
			{
				Subsystem->ApplyPrefabEdits(ScratchPrefab.Prefab);
				Compiled = Subsystem->GetPrefab(ScratchPrefab.Prefab);
			});
			ExpectNoException();
			PrefabChild = nullptr;
			PrefabGrandchild = nullptr;
			if (!TestNotNull(TEXT("Compiled prefab"), Compiled.GeneratedClass.Get()))
			{
				return;
			}
			verse::entity* Instance = CreateLevelEntity(TEXT("Instance"), Compiled.GeneratedClass);
			if (!TestNotNull(TEXT("Instance"), Instance))
			{
				return;
			}
			const TArray<verse::entity*> InheritedChildren = GetChildren(Instance);
			if (!TestEqual(TEXT("Inherited children"), InheritedChildren.Num(), 1))
			{
				return;
			}
			// The instance root's own transform is not an override; moving the inherited child makes one.
			RaisedErrors->CaptureErrorsIn([this, &InheritedChildren]()
			{
				Subsystem->SetEntityTransform(InheritedChildren[0], FTransform(FVector(100.0, 200.0, 300.0)));
			});
			ExpectNoException();
			const int32 SourceOverrides = Subsystem->GetPrefabOverrides(Instance).NumOverrides;
			TestTrue(TEXT("Source has overrides"), SourceOverrides > 0);

			ExpectRaise(TEXT("derived children"), [this, &InheritedChildren]() { Subsystem->DuplicateEntity(InheritedChildren[0]); });

			verse::entity* Copy = Cast<verse::entity>(DuplicateThroughSubsystem(Instance).Entity);
			if (!TestNotNull(TEXT("Copy"), Copy))
			{
				return;
			}
			LevelRoots.Add(Copy);
			TestTrue(TEXT("Copy is an instance of the same prefab"), Copy->GetClass() == Compiled.GeneratedClass.Get());
			const TArray<verse::entity*> CopiedChildren = GetChildren(Copy);
			if (TestEqual(TEXT("Copy has the inherited child"), CopiedChildren.Num(), 1))
			{
				TestTrue(TEXT("Copy's inherited child keeps the override"),
					Subsystem->GetEntityTransform(CopiedChildren[0]).GetLocation().Equals(FVector(100.0, 200.0, 300.0), 1.e-3));
			}
			TestEqual(TEXT("Copy has the same overrides"), Subsystem->GetPrefabOverrides(Copy).NumOverrides, SourceOverrides);
			TestTrue(TEXT("Copy keeps the world transform"),
				Subsystem->GetEntityTransform(Copy).Equals(Subsystem->GetEntityTransform(Instance), 1.e-4));
		});

		It(TEXT("Is undone in one step"), [this]()
		{
			verse::entity* Parent = CreateLevelEntity(TEXT("Parent"), verse::entity::StaticClass());
			verse::entity* Child = Parent ? CreateLevelEntity(TEXT("Child"), verse::entity::StaticClass(), Parent) : nullptr;
			if (!TestNotNull(TEXT("Child"), Child))
			{
				return;
			}

			const int32 QueueLength = GetUndoQueueLength();
			if (!TestNotNull(TEXT("Copy"), DuplicateThroughSubsystem(Child).Entity.Get()))
			{
				return;
			}
			if (!TestEqual(TEXT("Transactions"), GetUndoQueueLength(), QueueLength + 1))
			{
				return;
			}

			GEditor->UndoTransaction();

			const TArray<verse::entity*> Children = GetChildren(Parent);
			TestTrue(TEXT("Only the source is left under the parent"), Children.Num() == 1 && Children[0] == Child);
		});

		It(TEXT("Copies an entity at the level's root and is undone in one step"), [this]()
		{
			verse::entity* Source = nullptr;
			RaisedErrors->CaptureErrorsIn([this, &Source]()
			{
				// No trailing digits: the copy naming would read them as a suffix to increment.
				Source = Cast<verse::entity>(Subsystem->CreateEntity(
					verse::entity::StaticClass(), FTransform::Identity, FString::Printf(TEXT("DupTop_%s_X"), *RunId)).Entity);
			});
			ExpectNoException();
			if (!TestNotNull(TEXT("Source"), Source))
			{
				return;
			}
			LevelRoots.Add(Source);

			const int32 QueueLength = GetUndoQueueLength();
			const FSceneGraphEntityInfo CopyInfo = DuplicateThroughSubsystem(Source);
			verse::entity* Copy = Cast<verse::entity>(CopyInfo.Entity);
			if (!TestNotNull(TEXT("Copy"), Copy))
			{
				return;
			}
			TestTrue(TEXT("Copy is under the level's root"), Copy->GetParentNative() == Source->GetParentNative());
			TestEqual(TEXT("Copy is named as the editor names copies"), CopyInfo.Name, FString::Printf(TEXT("DupTop_%s_X2"), *RunId));
			if (!TestEqual(TEXT("Transactions"), GetUndoQueueLength(), QueueLength + 1))
			{
				LevelRoots.Add(Copy);
				return;
			}

			const TWeakObjectPtr<verse::entity> WeakCopy(Copy);
			GEditor->UndoTransaction();

			TestTrue(TEXT("The copy is gone from the level's root"),
				!WeakCopy.IsValid() || WeakCopy->GetParentNative() != Source->GetParentNative());
		});

		It(TEXT("Raises on a null entity"), [this]()
		{
			ExpectRaise(TEXT("No entity was provided"), [this]() { Subsystem->DuplicateEntity(nullptr); });
		});

		It(TEXT("Refuses what SceneGraph.EntityExport does not allow copying"), [this]()
		{
			verse::entity* Entity = CreateLevelEntity(TEXT("Entity"), verse::entity::StaticClass());
			IConsoleVariable* EntityExport = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.EntityExport"));
			if (!TestNotNull(TEXT("Entity"), Entity) || !TestNotNull(TEXT("SceneGraph.EntityExport"), EntityExport))
			{
				return;
			}
			const int32 PreviousEntityExport = EntityExport->GetInt();
			EntityExport->Set(0, ECVF_SetByCode);
			ON_SCOPE_EXIT
			{
				EntityExport->Set(PreviousEntityExport, ECVF_SetByCode);
			};

			ExpectRaise(TEXT("SceneGraph.EntityExport"), [this, Entity]() { Subsystem->DuplicateEntity(Entity); });
		});

		It(TEXT("Refuses the engine's roots and a prefab's own root, opening no transaction"), [this]()
		{
			verse::entity* Entity = CreateLevelEntity(TEXT("Entity"), verse::entity::StaticClass());
			verse::entity* LevelRoot = Entity ? Entity->GetParentNative() : nullptr;
			if (!TestNotNull(TEXT("Level root"), LevelRoot) || !CreateScratchPrefab())
			{
				return;
			}

			const int32 QueueLength = GetUndoQueueLength();
			ExpectRaise(TEXT("Root entities cannot be duplicated"), [this, LevelRoot]() { Subsystem->DuplicateEntity(LevelRoot); });
			ExpectRaise(TEXT("Class default entities"), [this]() { Subsystem->DuplicateEntity(ScratchPrefab.RootEntity); });
			TestEqual(TEXT("Transactions"), GetUndoQueueLength(), QueueLength);
		});

		It(TEXT("Refuses an entity whose package is not writable"), [this]()
		{
			if (!CreateScratchPrefab())
			{
				return;
			}

			const FName PermissionOwner("SceneGraphDuplicateEntitySpec");
			IAssetTools::Get().GetWritableFolderPermissionList()->AddDenyListItem(
				PermissionOwner, FPackageName::GetLongPackagePath(ScratchPrefab.Prefab->GetPackage()->GetName()));
			ON_SCOPE_EXIT
			{
				IAssetTools::Get().GetWritableFolderPermissionList()->UnregisterOwner(PermissionOwner);
			};

			ExpectRaise(TEXT("read-only"), [this]() { Subsystem->DuplicateEntity(PrefabChild); });
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
