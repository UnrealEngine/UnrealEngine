// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Containers/UnrealString.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "IAssetTools.h"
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
#include "Templates/UniquePtr.h"
#include "Tests/SceneGraphEditorSubsystemTestUtils.h"
#include "UObject/Package.h"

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
}

#endif // WITH_DEV_AUTOMATION_TESTS
