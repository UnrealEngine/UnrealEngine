// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/UnrealString.h"
#include "Entity.h"  // verse::entity::StaticClass(), for the CDO cases
#include "EntityPrefab.h"
#include "IAssetTools.h"
#include "LevelEntity.h"      // verse::level_entity: @hide_in_editor, the engine-internal base case
#include "Math/Transform.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/NamePermissionList.h"
#include "Misc/ScopeExit.h"
#include "SceneGraph/SceneGraphEditorSubsystem.h"
#include "SimulationEntity.h" // verse::simulation_entity: hidden, yet an offered prefab base
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "Tests/SceneGraphEditorSubsystemTestUtils.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::SceneGraphEditorSubsystem::Tests
{
	// A folder of the project's own, resolved by the subsystem. It can't be /Temp: that root is
	// read-only, and the subsystem refuses to create assets there. Nothing here is ever saved.
	const FString PrefabScratchFolder = TEXT("SceneGraphEditorSubsystemSpec");

	const FString PrefabScratchNamePrefix = TEXT("SceneGraphEditorSubsystemSpec_");
}

BEGIN_DEFINE_SPEC(
	FSceneGraphEditorSubsystemPrefabSpec,
	TEXT("SceneGraph.Prefabs.EditorSubsystem"),
	UE::SceneGraphEditorSubsystem::Tests::TestFlags)

	void ExpectNoException()
	{
		check(RaisedErrors.IsValid());
		TestEqual(TEXT("Error"), *RaisedErrors->GetErrors(), TEXT(""));
		// Recreate (not Reset/destroy) so multi-cycle tests can keep capturing.
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
	}

	FString ExpectRaise(const FString& ErrorMessage, TFunctionRef<void()> Call)
	{
		check(RaisedErrors.IsValid());
		AddExpectedMessagePlain(ErrorMessage, ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		RaisedErrors->CaptureErrorsIn(Call);
		const FString Raised = RaisedErrors->GetErrors();
		TestTrue(*FString::Printf(TEXT("Error contains '%s'"), *ErrorMessage), Raised.Contains(ErrorMessage));
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
		return Raised;
	}

	// A name no asset can already be using, so the collision pre-check never fires by accident.
	FString UniqueAssetName() const
	{
		return FString::Printf(TEXT("%s%s"), *UE::SceneGraphEditorSubsystem::Tests::PrefabScratchNamePrefix,
			*FGuid::NewGuid().ToString(EGuidFormats::Short));
	}

	// Creates a scratch prefab through the subsystem itself; the returned Prefab is null on failure.
	// The caller asserts via ExpectNoException and cleans up with DeleteScratchPrefab.
	FSceneGraphPrefabInfo CreateScratchPrefab()
	{
		check(RaisedErrors.IsValid());
		FSceneGraphPrefabInfo Info;
		const FString AssetName = UniqueAssetName();
		RaisedErrors->CaptureErrorsIn([this, &Info, &AssetName]()
		{
			Info = Subsystem->CreatePrefab(UE::SceneGraphEditorSubsystem::Tests::PrefabScratchFolder, AssetName);
		});
		return Info;
	}

	// Places an entity of the given class in the editor world - a prefab instance when the class is a
	// prefab's generated class, and a plain entity otherwise. Null on failure; the caller asserts via
	// ExpectNoException.
	UBaseEntity* PlaceScratchEntity(TSubclassOf<UBaseEntity> EntityClass, UBaseEntity* ParentEntity = nullptr)
	{
		check(RaisedErrors.IsValid());
		FSceneGraphEntityInfo Placed;
		RaisedErrors->CaptureErrorsIn([this, &Placed, &EntityClass, ParentEntity]()
		{
			Placed = Subsystem->CreateEntity(
				EntityClass, FTransform::Identity, TEXT("SceneGraphEditorSubsystemSpecEntity"), ParentEntity);
		});
		return Placed.Entity;
	}

	void DeleteScratchEntity(UBaseEntity* Entity)
	{
		if (!Entity)
		{
			return;
		}
		check(RaisedErrors.IsValid());
		RaisedErrors->CaptureErrorsIn([this, Entity]() { Subsystem->DeleteEntity(Entity); });
	}

	// Deletes the given entities, skipping any no longer placed in the scene. A conversion moves
	// its source entities into the prefab, so a handle to one can outlive its placement.
	void DeleteScratchEntitiesIfPlaced(const TArray<UBaseEntity*>& Entities)
	{
		check(RaisedErrors.IsValid());
		TArray<FSceneGraphEntityInfo> Placed;
		RaisedErrors->CaptureErrorsIn([this, &Placed]() { Placed = Subsystem->FindEntities(); });
		for (const FSceneGraphEntityInfo& Info : Placed)
		{
			if (Entities.Contains(Info.Entity.Get()))
			{
				DeleteScratchEntity(Info.Entity.Get());
			}
		}
	}

	// Every entity in the scene that is an instance of the given class. CreatePrefabFromEntities
	// swaps an instance in for the entities it converts without handing it back, so the only way to
	// reach it is by its class.
	TArray<UBaseEntity*> FindScratchInstancesOf(TSubclassOf<UBaseEntity> EntityClass)
	{
		TArray<UBaseEntity*> Found;
		if (!EntityClass)
		{
			return Found;
		}
		check(RaisedErrors.IsValid());
		TArray<FSceneGraphEntityInfo> Placed;
		RaisedErrors->CaptureErrorsIn([this, &Placed]() { Placed = Subsystem->FindEntities(); });
		for (const FSceneGraphEntityInfo& Info : Placed)
		{
			if (Info.EntityClass.Get() == EntityClass.Get())
			{
				Found.Add(Info.Entity.Get());
			}
		}
		return Found;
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

	// Every scratch prefab still in memory. The create tools build the asset before the steps
	// that can still raise, so a late failure returns nothing while the asset stays behind.
	void DeleteScratchPrefabs()
	{
		for (TObjectIterator<UEntityPrefab> It; It; ++It)
		{
			if (It->GetName().StartsWith(UE::SceneGraphEditorSubsystem::Tests::PrefabScratchNamePrefix))
			{
				DeleteScratchPrefab(*It);
			}
		}
	}

private:
	TUniquePtr<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors> RaisedErrors;
	USceneGraphEditorSubsystem* Subsystem = nullptr;

END_DEFINE_SPEC(FSceneGraphEditorSubsystemPrefabSpec)

void FSceneGraphEditorSubsystemPrefabSpec::Define()
{
	using UE::SceneGraphEditorSubsystem::Tests::PrefabScratchFolder;

	BeforeEach([this]()
	{
		Subsystem = UE::SceneGraphEditorSubsystem::Tests::GetSubsystem();
		check(Subsystem);
		RaisedErrors = MakeUnique<UE::SceneGraphEditorSubsystem::Tests::FRaisedErrors>();
	});

	AfterEach([this]()
	{
		DeleteScratchPrefabs();
		if (RaisedErrors.IsValid())
		{
			ExpectNoException();
		}
	});

	Describe(TEXT("CreatePrefab"), [this]()
	{
		It(TEXT("Creates an empty prefab with a generated class and a root entity"), [this]()
		{
			const FSceneGraphPrefabInfo Info = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Info.Prefab); };
			ExpectNoException();
			TestNotNull(TEXT("A prefab asset was created"), Info.Prefab.Get());
			if (!Info.Prefab)
			{
				return;
			}
			TestEqual(TEXT("Name is the asset's name"), Info.Name, Info.Prefab->GetName());
			TestNotNull(TEXT("Instances can be placed from the generated class"), Info.GeneratedClass.Get());
			TestNotNull(TEXT("The prefab's contents are reachable as an entity"), Info.RootEntity.Get());
			TestSamePtr(TEXT("ParentClass is the entity base"), Info.ParentClass.Get(), verse::entity::StaticClass());
		});

		It(TEXT("Creates a prefab deriving from another entity class, and reports the parent"), [this]()
		{
			// Another prefab's generated class is the entity class a creator most often derives from,
			// and unlike a native class it is guaranteed not to be the entity base.
			const FSceneGraphPrefabInfo Base = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Base.Prefab); };
			ExpectNoException();
			if (!Base.Prefab || !Base.GeneratedClass)
			{
				return;
			}

			FSceneGraphPrefabInfo Derived;
			ON_SCOPE_EXIT { DeleteScratchPrefab(Derived.Prefab); };
			const FString AssetName = UniqueAssetName();
			RaisedErrors->CaptureErrorsIn([this, &Derived, &AssetName, &Base]()
			{
				Derived = Subsystem->CreatePrefab(PrefabScratchFolder, AssetName, Base.GeneratedClass);
			});
			ExpectNoException();
			TestNotNull(TEXT("A derived prefab asset was created"), Derived.Prefab.Get());
			TestSamePtr(TEXT("The parent class is reported"),
				Derived.ParentClass.Get(), Base.GeneratedClass.Get());
		});

		It(TEXT("Creates a simulation prefab from the simulation entity base"), [this]()
		{
			// simulation_entity is hidden but is what the editor's Simulation Prefab factory derives from,
			// so it is the one hidden class the parent-class rule lets through.
			FSceneGraphPrefabInfo Info;
			ON_SCOPE_EXIT { DeleteScratchPrefab(Info.Prefab); };
			const FString AssetName = UniqueAssetName();
			RaisedErrors->CaptureErrorsIn([this, &Info, &AssetName]()
			{
				Info = Subsystem->CreatePrefab(PrefabScratchFolder, AssetName,
					verse::simulation_entity::StaticClass());
			});
			ExpectNoException();
			TestNotNull(TEXT("A simulation prefab asset was created"), Info.Prefab.Get());
			TestSamePtr(TEXT("The simulation entity base is reported"),
				Info.ParentClass.Get(), verse::simulation_entity::StaticClass());
		});

		It(TEXT("Raises on an engine-internal entity class as the prefab base"), [this]()
		{
			// A prefab class does not inherit its base's hidden flags, so deriving from one would produce
			// a placeable stand-in for a class the editor does not offer.
			const FString AssetName = UniqueAssetName();
			ExpectRaise(TEXT("engine-internal entity class"), [this, &AssetName]()
			{
				Subsystem->CreatePrefab(PrefabScratchFolder, AssetName,
					verse::level_entity::StaticClass());
			});
		});

		It(TEXT("Raises when no asset name is given"), [this]()
		{
			ExpectRaise(TEXT("No asset name was provided"), [this]()
			{
				Subsystem->CreatePrefab(PrefabScratchFolder, TEXT(""));
			});
		});

		It(TEXT("Raises on an asset name that is not a legal object name"), [this]()
		{
			// A separator in the name would otherwise pass as extra folder nesting: the path stays legal,
			// so the collision check looks for the wrong object and the asset is created with a name no
			// object can carry.
			ExpectRaise(TEXT("is not a valid asset name"), [this]()
			{
				Subsystem->CreatePrefab(PrefabScratchFolder, TEXT("Nested/Name"));
			});
		});

		It(TEXT("Raises on a folder that is not a mounted content path"), [this]()
		{
			const FString AssetName = UniqueAssetName();
			const FString Raised = ExpectRaise(TEXT("is not a valid asset path"), [this, &AssetName]()
			{
				Subsystem->CreatePrefab(TEXT("/NoSuchMountRoot_ZZZ/Prefabs"), AssetName);
			});
			// The engine's own reason lists every mounted root, which runs past 100K characters in a large project.
			TestFalse(TEXT("The error does not list every mounted root"), Raised.Contains(TEXT("/Engine/")));
		});

		It(TEXT("Raises on a folder the host does not allow writing to"), [this]()
		{
			// UEFN narrows the writable folders to the open project's own, but a plain editor narrows none, so the spec locks one.
			const FName PermissionOwner("SceneGraphEditorSubsystemSpec");
			const FString LockedFolder = FString::Printf(
				TEXT("/Game/%s/Locked"), *UE::SceneGraphEditorSubsystem::Tests::PrefabScratchFolder);
			IAssetTools::Get().GetWritableFolderPermissionList()->AddDenyListItem(PermissionOwner, LockedFolder);
			ON_SCOPE_EXIT
			{
				IAssetTools::Get().GetWritableFolderPermissionList()->UnregisterOwner(PermissionOwner);
			};

			const FString AssetName = UniqueAssetName();
			ExpectRaise(TEXT("is not writable in this project"), [this, &LockedFolder, &AssetName]()
			{
				Subsystem->CreatePrefab(LockedFolder, AssetName);
			});
		});

		It(TEXT("Raises on a folder under a read-only content root"), [this]()
		{
			// An asset there could never be saved, so it is refused rather than half-created.
			const FString AssetName = UniqueAssetName();
			ExpectRaise(TEXT("is not a valid asset path"), [this, &AssetName]()
			{
				Subsystem->CreatePrefab(TEXT("/Temp/SceneGraphEditorSubsystemSpec"), AssetName);
			});
		});

		It(TEXT("Raises rather than overwriting an asset that already exists"), [this]()
		{
			const FSceneGraphPrefabInfo Info = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Info.Prefab); };
			ExpectNoException();
			if (!Info.Prefab)
			{
				return;
			}

			// This is the guard that keeps CreateBlueprint's check() on a duplicate name unreachable.
			ExpectRaise(TEXT("An asset already exists at"), [this, &Info]()
			{
				Subsystem->CreatePrefab(PrefabScratchFolder, Info.Name);
			});
		});
	});

	Describe(TEXT("CreatePrefabFromEntities"), [this]()
	{
		It(TEXT("Builds a prefab out of placed entities and swaps an instance in for them"), [this]()
		{
			// The sources have to be siblings of one another, which two entities placed at the root are.
			UBaseEntity* First = PlaceScratchEntity(verse::entity::StaticClass());
			UBaseEntity* Second = PlaceScratchEntity(verse::entity::StaticClass());
			FSceneGraphPrefabInfo Info;
			ON_SCOPE_EXIT
			{
				// A successful conversion leaves an instance standing in for the sources, so cleanup
				// goes by what is still placed rather than by what the tool handed back.
				for (UBaseEntity* Instance : FindScratchInstancesOf(Info.GeneratedClass))
				{
					DeleteScratchEntity(Instance);
				}
				DeleteScratchEntitiesIfPlaced({First, Second});
			};
			ExpectNoException();
			if (!First || !Second)
			{
				return;
			}

			const FString AssetName = UniqueAssetName();
			RaisedErrors->CaptureErrorsIn([this, &Info, First, Second, &AssetName]()
			{
				Info = Subsystem->CreatePrefabFromEntities({First, Second}, PrefabScratchFolder, AssetName);
			});
			ExpectNoException();
			TestNotNull(TEXT("A prefab asset was created"), Info.Prefab.Get());
			TestNotNull(TEXT("Instances can be placed from the generated class"), Info.GeneratedClass.Get());
			TestNotNull(TEXT("The prefab's contents are reachable as an entity"), Info.RootEntity.Get());
			if (!Info.GeneratedClass)
			{
				return;
			}

			const TArray<UBaseEntity*> Instances = FindScratchInstancesOf(Info.GeneratedClass);
			ExpectNoException();
			TestEqual(TEXT("One instance of the new prefab stands in the scene"), Instances.Num(), 1);
		});

		It(TEXT("Raises when no entities are given"), [this]()
		{
			const FString AssetName = UniqueAssetName();
			ExpectRaise(TEXT("No entities were provided"), [this, &AssetName]()
			{
				Subsystem->CreatePrefabFromEntities({}, PrefabScratchFolder, AssetName);
			});
		});

		It(TEXT("Raises on a null entity"), [this]()
		{
			const FString AssetName = UniqueAssetName();
			ExpectRaise(TEXT("No entity was provided"), [this, &AssetName]()
			{
				Subsystem->CreatePrefabFromEntities({nullptr}, PrefabScratchFolder, AssetName);
			});
		});

		It(TEXT("Raises on entities that are not siblings of one another"), [this]()
		{
			// The sources are grouped under one new parent, so two different parents cannot be mixed. A
			// parent and its own descendant can be: the whole subtree moves.
			UBaseEntity* FirstParent = PlaceScratchEntity(verse::entity::StaticClass());
			UBaseEntity* SecondParent = PlaceScratchEntity(verse::entity::StaticClass());
			UBaseEntity* FirstChild = PlaceScratchEntity(verse::entity::StaticClass(), FirstParent);
			UBaseEntity* SecondChild = PlaceScratchEntity(verse::entity::StaticClass(), SecondParent);
			// Deleting each parent takes its child with it.
			ON_SCOPE_EXIT
			{
				DeleteScratchEntity(FirstParent);
				DeleteScratchEntity(SecondParent);
			};
			ExpectNoException();
			if (!FirstChild || !SecondChild)
			{
				return;
			}

			const FString AssetName = UniqueAssetName();
			ExpectRaise(TEXT("can't be created from these entities"), [this, FirstChild, SecondChild, &AssetName]()
			{
				Subsystem->CreatePrefabFromEntities({FirstChild, SecondChild}, PrefabScratchFolder, AssetName);
			});
		});

		It(TEXT("Raises on an entity that is not placed in a scene"), [this]()
		{
			// A class-default entity belongs to no world, so there is nothing to convert; the refusal
			// has to come before any asset is created.
			UBaseEntity* DefaultEntity = Cast<UBaseEntity>(verse::entity::StaticClass()->GetDefaultObject());
			if (!DefaultEntity)
			{
				return;
			}
			const FString AssetName = UniqueAssetName();
			ExpectRaise(TEXT("can't be created from these entities"), [this, DefaultEntity, &AssetName]()
			{
				Subsystem->CreatePrefabFromEntities({DefaultEntity}, PrefabScratchFolder, AssetName);
			});
		});
	});

	Describe(TEXT("ListPrefabs"), [this]()
	{
		It(TEXT("Lists an unsaved prefab by a case-insensitive substring of its name, with its registry row"), [this]()
		{
			const FSceneGraphPrefabInfo Created = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Created.Prefab); };
			ExpectNoException();
			if (!Created.Prefab)
			{
				return;
			}

			FSceneGraphPrefabList List;
			RaisedErrors->CaptureErrorsIn([this, &List, &Created]() { List = Subsystem->ListPrefabs(Created.Name.ToLower()); });
			ExpectNoException();
			TestNotEqual(TEXT("Coverage is available"), List.Coverage.Status, ESceneGraphCoverageStatus::Unavailable);
			TestEqual(TEXT("One prefab matches"), List.NumMatchingPrefabs, 1);
			if (!TestEqual(TEXT("One row is returned"), List.Prefabs.Num(), 1))
			{
				return;
			}
			const FSceneGraphPrefabSummary& Row = List.Prefabs[0];
			TestEqual(TEXT("PrefabPath is the asset"), Row.PrefabPath.ToString(), Created.Prefab->GetPathName());
			TestEqual(TEXT("Name is the asset name"), Row.Name, Created.Name);
			TestEqual(TEXT("PackageName is the asset's package"), Row.PackageName, Created.Prefab->GetPackage()->GetName());
			TestEqual(TEXT("ParentClassPath is the entity base"), Row.ParentClassPath.ToString(), Created.Prefab->ParentClass->GetPathName());
			TestFalse(TEXT("A prefab on a native base does not derive from a prefab"), Row.bDerivesFromPrefab);
		});

		It(TEXT("Marks a prefab deriving from another prefab, naming the base prefab's class"), [this]()
		{
			const FSceneGraphPrefabInfo Base = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Base.Prefab); };
			ExpectNoException();
			if (!Base.Prefab || !Base.GeneratedClass)
			{
				return;
			}

			FSceneGraphPrefabInfo Derived;
			ON_SCOPE_EXIT { DeleteScratchPrefab(Derived.Prefab); };
			const FString AssetName = UniqueAssetName();
			RaisedErrors->CaptureErrorsIn([this, &Derived, &AssetName, &Base]()
			{
				Derived = Subsystem->CreatePrefab(PrefabScratchFolder, AssetName, Base.GeneratedClass);
			});
			ExpectNoException();
			if (!Derived.Prefab)
			{
				return;
			}

			FSceneGraphPrefabList List;
			RaisedErrors->CaptureErrorsIn([this, &List, &AssetName]() { List = Subsystem->ListPrefabs(AssetName); });
			ExpectNoException();
			if (!TestEqual(TEXT("One row is returned"), List.Prefabs.Num(), 1))
			{
				return;
			}
			TestTrue(TEXT("Derives from a prefab"), List.Prefabs[0].bDerivesFromPrefab);
			TestEqual(TEXT("ParentClassPath is the base prefab's class"), List.Prefabs[0].ParentClassPath.ToString(), Base.GeneratedClass->GetPathName());
		});

		It(TEXT("Counts matches past MaxResults and reports the cap as partial coverage"), [this]()
		{
			const FSceneGraphPrefabInfo Created = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Created.Prefab); };
			ExpectNoException();
			if (!Created.Prefab)
			{
				return;
			}

			FSceneGraphPrefabList List;
			RaisedErrors->CaptureErrorsIn([this, &List, &Created]() { List = Subsystem->ListPrefabs(Created.Name, /*MaxResults=*/ 0); });
			ExpectNoException();
			TestTrue(TEXT("No rows are returned"), List.Prefabs.IsEmpty());
			TestEqual(TEXT("The match is still counted"), List.NumMatchingPrefabs, 1);
			TestEqual(TEXT("Coverage is partial"), List.Coverage.Status, ESceneGraphCoverageStatus::Partial);
			TestTrue(TEXT("MaxResults is the reason"), List.Coverage.Reasons.Contains(TEXT("MaxResults")));
		});
	});

	Describe(TEXT("GetPrefab"), [this]()
	{
		It(TEXT("Reads a prefab's handles back"), [this]()
		{
			const FSceneGraphPrefabInfo Created = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Created.Prefab); };
			ExpectNoException();
			if (!Created.Prefab)
			{
				return;
			}

			FSceneGraphPrefabInfo Read;
			RaisedErrors->CaptureErrorsIn([this, &Read, &Created]() { Read = Subsystem->GetPrefab(Created.Prefab); });
			ExpectNoException();
			TestSamePtr(TEXT("Same prefab"), Read.Prefab.Get(), Created.Prefab.Get());
			TestSamePtr(TEXT("Same generated class"), Read.GeneratedClass.Get(), Created.GeneratedClass.Get());
			TestSamePtr(TEXT("Same root entity"), Read.RootEntity.Get(), Created.RootEntity.Get());
		});

		It(TEXT("Raises on a null prefab"), [this]()
		{
			ExpectRaise(TEXT("No prefab was provided"), [this]() { Subsystem->GetPrefab(nullptr); });
		});
	});

	Describe(TEXT("GetPrefabForEntity"), [this]()
	{
		It(TEXT("Resolves an entity in a prefab's contents back to the prefab"), [this]()
		{
			const FSceneGraphPrefabInfo Created = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Created.Prefab); };
			ExpectNoException();
			if (!Created.Prefab || !Created.RootEntity)
			{
				return;
			}

			FSceneGraphPrefabInfo Resolved;
			RaisedErrors->CaptureErrorsIn([this, &Resolved, &Created]()
			{
				Resolved = Subsystem->GetPrefabForEntity(Created.RootEntity);
			});
			ExpectNoException();
			TestSamePtr(TEXT("Resolves to the owning prefab"), Resolved.Prefab.Get(), Created.Prefab.Get());
		});

		It(TEXT("Raises for an entity that comes from no prefab"), [this]()
		{
			UBaseEntity* DefaultEntity = Cast<UBaseEntity>(verse::entity::StaticClass()->GetDefaultObject());
			if (!DefaultEntity)
			{
				return;
			}
			ExpectRaise(TEXT("does not come from a prefab"), [this, DefaultEntity]() { Subsystem->GetPrefabForEntity(DefaultEntity); });
		});

		It(TEXT("Raises on a null entity"), [this]()
		{
			ExpectRaise(TEXT("No entity was provided"), [this]() { Subsystem->GetPrefabForEntity(nullptr); });
		});
	});

	Describe(TEXT("GetPrefabParentChain"), [this]()
	{
		It(TEXT("Walks from a derived prefab to its base prefab and ends at the native entity class"), [this]()
		{
			const FSceneGraphPrefabInfo Base = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Base.Prefab); };
			ExpectNoException();
			if (!Base.Prefab || !Base.GeneratedClass)
			{
				return;
			}

			FSceneGraphPrefabInfo Derived;
			ON_SCOPE_EXIT { DeleteScratchPrefab(Derived.Prefab); };
			const FString AssetName = UniqueAssetName();
			RaisedErrors->CaptureErrorsIn([this, &Derived, &AssetName, &Base]()
			{
				Derived = Subsystem->CreatePrefab(PrefabScratchFolder, AssetName, Base.GeneratedClass);
			});
			ExpectNoException();
			if (!Derived.Prefab)
			{
				return;
			}

			FSceneGraphPrefabParentChain Chain;
			RaisedErrors->CaptureErrorsIn([this, &Chain, &Derived]() { Chain = Subsystem->GetPrefabParentChain(Derived.Prefab); });
			ExpectNoException();
			TestSamePtr(TEXT("The chain ends at the entity class"), Chain.NativeBaseClass.Get(), verse::entity::StaticClass());
			if (!TestEqual(TEXT("One base prefab is listed"), Chain.ParentChain.Num(), 1))
			{
				return;
			}
			const FSceneGraphPrefabChainLink& Link = Chain.ParentChain[0];
			TestSamePtr(TEXT("The link is the base prefab"), Link.Prefab.Prefab.Get(), Base.Prefab.Get());
			TestSamePtr(TEXT("The link carries the base prefab's class"), Link.Prefab.GeneratedClass.Get(), Base.GeneratedClass.Get());
			TestEqual(TEXT("The link names the base prefab's package"), Link.PackageName, Base.Prefab->GetPackage()->GetName());

			// The base itself derives from the native class directly, so its chain is empty without being an error
			RaisedErrors->CaptureErrorsIn([this, &Chain, &Base]() { Chain = Subsystem->GetPrefabParentChain(Base.Prefab); });
			ExpectNoException();
			TestTrue(TEXT("No base prefab is listed"), Chain.ParentChain.IsEmpty());
			TestSamePtr(TEXT("The empty chain still ends at the entity class"), Chain.NativeBaseClass.Get(), verse::entity::StaticClass());
		});

		It(TEXT("Raises on a null prefab"), [this]()
		{
			FSceneGraphPrefabParentChain Chain;
			ExpectRaise(TEXT("No prefab was provided"), [this, &Chain]() { Chain = Subsystem->GetPrefabParentChain(nullptr); });
			TestNull(TEXT("No native base is reported"), Chain.NativeBaseClass.Get());
		});
	});

	Describe(TEXT("ApplyPrefabEdits"), [this]()
	{
		It(TEXT("Recompiles a prefab, leaving it usable"), [this]()
		{
			const FSceneGraphPrefabInfo Created = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Created.Prefab); };
			ExpectNoException();
			if (!Created.Prefab)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, &Created]() { Subsystem->ApplyPrefabEdits(Created.Prefab); });
			ExpectNoException();

			// Recompiling reinstances the generated class, so the prefab is re-read rather than the
			// pre-compile handles being reused.
			FSceneGraphPrefabInfo Read;
			RaisedErrors->CaptureErrorsIn([this, &Read, &Created]() { Read = Subsystem->GetPrefab(Created.Prefab); });
			ExpectNoException();
			TestNotNull(TEXT("The prefab still has a generated class"), Read.GeneratedClass.Get());
			TestNotNull(TEXT("The prefab's contents are still reachable"), Read.RootEntity.Get());
		});

		It(TEXT("Raises on a null prefab"), [this]()
		{
			ExpectRaise(TEXT("No prefab was provided"), [this]() { Subsystem->ApplyPrefabEdits(nullptr); });
		});
	});

	Describe(TEXT("ResetPrefabInstance"), [this]()
	{
		It(TEXT("Resets a placed prefab instance, leaving it in the scene"), [this]()
		{
			const FSceneGraphPrefabInfo Prefab = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Prefab.Prefab); };
			ExpectNoException();
			if (!Prefab.Prefab || !Prefab.GeneratedClass)
			{
				return;
			}
			UBaseEntity* Instance = PlaceScratchEntity(Prefab.GeneratedClass);
			ON_SCOPE_EXIT { DeleteScratchEntity(Instance); };
			ExpectNoException();
			if (!Instance)
			{
				return;
			}

			RaisedErrors->CaptureErrorsIn([this, Instance]() { Subsystem->ResetPrefabInstance(Instance); });
			ExpectNoException();
			// The reset restores the instance in place; only entities it had added are destroyed.
			TestTrue(TEXT("The instance is still in the scene"), IsValid(Instance));
		});

		It(TEXT("Raises on a null entity"), [this]()
		{
			ExpectRaise(TEXT("No entity was provided"), [this]() { Subsystem->ResetPrefabInstance(nullptr); });
		});

		It(TEXT("Raises on a prefab's own contents rather than a placed instance"), [this]()
		{
			// The prefab template's root is an archetype. It reads as a prefab instance root whenever the
			// prefab derives from another prefab, so the refusal rests on the template check.
			const FSceneGraphPrefabInfo Base = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Base.Prefab); };
			ExpectNoException();
			if (!Base.Prefab || !Base.GeneratedClass)
			{
				return;
			}

			FSceneGraphPrefabInfo Derived;
			ON_SCOPE_EXIT { DeleteScratchPrefab(Derived.Prefab); };
			const FString AssetName = UniqueAssetName();
			RaisedErrors->CaptureErrorsIn([this, &Derived, &AssetName, &Base]()
			{
				Derived = Subsystem->CreatePrefab(PrefabScratchFolder, AssetName, Base.GeneratedClass);
			});
			ExpectNoException();
			if (!Derived.RootEntity)
			{
				return;
			}

			ExpectRaise(TEXT("is not placed in a level"), [this, &Derived]()
			{
				Subsystem->ResetPrefabInstance(Derived.RootEntity);
			});
		});

		It(TEXT("Raises on a placed entity that is not a prefab instance"), [this]()
		{
			UBaseEntity* Entity = PlaceScratchEntity(verse::entity::StaticClass());
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			ExpectRaise(TEXT("is not the root entity of a prefab instance"), [this, Entity]() { Subsystem->ResetPrefabInstance(Entity); });
		});
	});

	Describe(TEXT("BreakPrefabInstance"), [this]()
	{
		It(TEXT("Detaches a placed prefab instance, leaving an entity that comes from no prefab"), [this]()
		{
			const FSceneGraphPrefabInfo Prefab = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Prefab.Prefab); };
			ExpectNoException();
			if (!Prefab.Prefab || !Prefab.GeneratedClass)
			{
				return;
			}
			UBaseEntity* Instance = PlaceScratchEntity(Prefab.GeneratedClass);
			ExpectNoException();
			if (!Instance)
			{
				return;
			}

			// A successful break recreates the entity, so the detached one is what gets cleaned up.
			FSceneGraphEntityInfo Broken;
			ON_SCOPE_EXIT { DeleteScratchEntity(Broken.Entity ? Broken.Entity.Get() : Instance); };
			RaisedErrors->CaptureErrorsIn([this, &Broken, Instance]()
			{
				Broken = Subsystem->BreakPrefabInstance(Instance);
			});
			ExpectNoException();
			TestNotNull(TEXT("An entity replaces the instance"), Broken.Entity.Get());
			if (!Broken.Entity)
			{
				return;
			}
			// The break swaps the prefab's generated class for the plain entity base; reporting the class
			// is why this hands back an FSceneGraphEntityInfo rather than the entity alone.
			TestSamePtr(TEXT("The entity is no longer of the prefab's class"),
				Broken.EntityClass.Get(), verse::entity::StaticClass());

			// The detached entity no longer derives from the prefab, which is what the break is for.
			ExpectRaise(TEXT("does not come from a prefab"), [this, &Broken]() { Subsystem->GetPrefabForEntity(Broken.Entity); });
		});

		It(TEXT("Raises on a null entity"), [this]()
		{
			ExpectRaise(TEXT("No entity was provided"), [this]() { Subsystem->BreakPrefabInstance(nullptr); });
		});

		It(TEXT("Raises on a prefab's own contents rather than a placed instance"), [this]()
		{
			// Breaking a prefab template's root would recreate it, rewriting the asset's own contents.
			const FSceneGraphPrefabInfo Base = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Base.Prefab); };
			ExpectNoException();
			if (!Base.Prefab || !Base.GeneratedClass)
			{
				return;
			}

			FSceneGraphPrefabInfo Derived;
			ON_SCOPE_EXIT { DeleteScratchPrefab(Derived.Prefab); };
			const FString AssetName = UniqueAssetName();
			RaisedErrors->CaptureErrorsIn([this, &Derived, &AssetName, &Base]()
			{
				Derived = Subsystem->CreatePrefab(PrefabScratchFolder, AssetName, Base.GeneratedClass);
			});
			ExpectNoException();
			if (!Derived.RootEntity)
			{
				return;
			}

			ExpectRaise(TEXT("is not placed in a level"), [this, &Derived]()
			{
				Subsystem->BreakPrefabInstance(Derived.RootEntity);
			});
		});

		It(TEXT("Raises on a placed entity that is not a prefab instance"), [this]()
		{
			UBaseEntity* Entity = PlaceScratchEntity(verse::entity::StaticClass());
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			ExpectRaise(TEXT("is not the root entity of a prefab instance"), [this, Entity]() { Subsystem->BreakPrefabInstance(Entity); });
		});
	});

	Describe(TEXT("GetPrefabOverrides"), [this]()
	{
		It(TEXT("Reports well-formed changes for a placed prefab instance"), [this]()
		{
			const FSceneGraphPrefabInfo Prefab = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Prefab.Prefab); };
			ExpectNoException();
			if (!Prefab.Prefab || !Prefab.GeneratedClass)
			{
				return;
			}
			UBaseEntity* Instance = PlaceScratchEntity(Prefab.GeneratedClass);
			ON_SCOPE_EXIT { DeleteScratchEntity(Instance); };
			ExpectNoException();
			if (!Instance)
			{
				return;
			}

			// Placing an instance sets its name and transform, so whether anything is recorded is the
			// engine's business; what is asserted is that every reported entry is usable.
			TArray<FSceneGraphPrefabOverride> Overrides;
			RaisedErrors->CaptureErrorsIn([this, &Overrides, Instance]()
			{
				Overrides = Subsystem->GetPrefabOverrides(Instance);
			});
			ExpectNoException();
			for (const FSceneGraphPrefabOverride& Override : Overrides)
			{
				TestNotNull(TEXT("The change names the object it was recorded on"), Override.Object.Get());
				TestFalse(TEXT("The change names a property"), Override.PropertyName.IsEmpty());
			}
		});

		It(TEXT("Raises on a null entity"), [this]()
		{
			ExpectRaise(TEXT("No entity was provided"), [this]() { Subsystem->GetPrefabOverrides(nullptr); });
		});

		It(TEXT("Raises on a prefab's own contents rather than a placed instance"), [this]()
		{
			const FSceneGraphPrefabInfo Created = CreateScratchPrefab();
			ON_SCOPE_EXIT { DeleteScratchPrefab(Created.Prefab); };
			ExpectNoException();
			if (!Created.Prefab || !Created.RootEntity)
			{
				return;
			}

			ExpectRaise(TEXT("is not placed in a level"), [this, &Created]()
			{
				Subsystem->GetPrefabOverrides(Created.RootEntity);
			});
		});

		It(TEXT("Raises on a placed entity that is not a prefab instance"), [this]()
		{
			UBaseEntity* Entity = PlaceScratchEntity(verse::entity::StaticClass());
			ON_SCOPE_EXIT { DeleteScratchEntity(Entity); };
			ExpectNoException();
			if (!Entity)
			{
				return;
			}

			ExpectRaise(TEXT("is not the root entity of a prefab instance"), [this, Entity]() { Subsystem->GetPrefabOverrides(Entity); });
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
