// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "ActorPartition/ActorPartitionSubsystem.h"
#include "Blueprint/ScriptExceptionCapture.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "EditorWorldUtils.h"
#include "Elements/Framework/EngineElementsLibrary.h"
#include "Elements/Framework/TypedElementSelectionSet.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptActor.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Controller.h"
#include "GameplayTagsManager.h"
#include "HAL/FileManager.h"
#include "IAssetTools.h"
#include "InstancedActorsData.h"
#include "InstancedActorsEditorScriptingLibrary.h"
#include "InstancedActorsIteration.h"
#include "InstancedActorsManager.h"
#include "InstancedActorsScriptingTestTypes.h"
#include "InstancedActorsSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Misc/NamePermissionList.h"
#include "Misc/PackageName.h"
#include "ScopedTransaction.h"
#include "Selection.h"
#include "Tests/AutomationCommon.h"
#include "Tests/TestAssetSandbox.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UnrealType.h"
#include <limits>

namespace UE::InstancedActorsTestSuite::Private
{
	// fills the data object to NumInstances slots, the index limit by default; the full-data-object refusals are tested against this state
	void FillDataObject(UInstancedActorsData& InstanceData, int32 NumInstances = FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX)
	{
		while (InstanceData.GetNumInstances() < NumInstances)
		{
			InstanceData.AddInstance(FTransform::Identity);
		}
	}

	// Runs Func with a script frame so RaiseScriptError reaches the capture; the empty string means nothing was raised.
	FString CaptureRaise(TFunctionRef<void()> Func)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([&Func]()
		{
			Func();
		});
		return Capture.GetCapturedMessage();
	}

	// An editor world initialized the way the level editor's is, with its own subsystems; never saved, so its map asset is not protected.
	struct FEditorWorldFixture
	{
		explicit FEditorWorldFixture(UPackage* Package = nullptr, FName WorldName = NAME_None
			, const UWorld::InitializationValues& InitializationValues = UWorld::InitializationValues())
		{
			// every editor world in the process needs its own name: UEntityStreamingSubsystem keys its editor instances by world name
			if (WorldName.IsNone())
			{
				WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("InstancedActorsScriptingTestWorld"));
			}
			// CreateWorld consumes the world partition request, InitWorld the rest
			UWorld* NewWorld = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/false, WorldName, Package, /*bAddToRoot*/false
				, /*InShaderPlatform (default)*/SP_NumPlatforms, &InitializationValues, /*bInSkipInitWorld*/true);
			Scope = MakeUnique<FScopedEditorWorld>(NewWorld, InitializationValues);
		}

		UWorld& World() const
		{
			return *Scope->GetWorld();
		}

		ULevel* Level() const
		{
			return World().PersistentLevel;
		}

		UInstancedActorsSubsystem* Subsystem() const
		{
			return World().GetSubsystem<UInstancedActorsSubsystem>();
		}

		TUniquePtr<FScopedEditorWorld> Scope;
	};

	// A game world with one hand-filled manager, before BeginPlay: the shape every "game world" raise is tested against.
	struct FGameWorldFixture
	{
		FGameWorldFixture()
		{
			if (!Wrapper.CreateTestWorld(EWorldType::Game) || Wrapper.GetTestWorld() == nullptr)
			{
				return;
			}
			Manager = Wrapper.GetTestWorld()->SpawnActor<AInstancedActorsManager>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (Manager == nullptr)
			{
				return;
			}
			UInstancedActorsData& InstanceData = Manager->GetOrCreateActorInstanceData(
				AInstancedActorsScriptingTestMeshActor::StaticClass(), FInstancedActorsTagSet(), /*bCreateEditorPreviewISMCs*/false);
			Handle = InstanceData.AddInstance(FTransform::Identity, /*bWorldSpace*/true);
		}

		// False when the world, the manager or the instance could not be made; a test asserts this before using them.
		bool IsReady() const
		{
			return Manager != nullptr && Handle.IsValid();
		}

		~FGameWorldFixture()
		{
			Wrapper.DestroyTestWorld(/*bForceGarbageCollect*/false);
		}

		FTestWorldWrapper Wrapper;
		AInstancedActorsManager* Manager = nullptr;
		FInstancedActorsInstanceHandle Handle;
	};

	// bLockInstanceLocation is private and editor-only; the tests reach it the way set_editor_property does.
	void SetLockInstanceLocation(AInstancedActorsManager& Manager, bool bLocked)
	{
		FBoolProperty* Property = FindFieldChecked<FBoolProperty>(AInstancedActorsManager::StaticClass(), TEXT("bLockInstanceLocation"));
		Property->SetPropertyValue_InContainer(&Manager, bLocked);
	}

	// The subsystem's default manager class is private; the "no default" raise needs it cleared.
	void SetDefaultManagerClass(UInstancedActorsSubsystem& Subsystem, UClass* ManagerClass)
	{
		FClassProperty* Property = FindFieldChecked<FClassProperty>(UInstancedActorsSubsystem::StaticClass(), TEXT("InstancedActorsManagerClass"));
		Property->SetObjectPropertyValue_InContainer(&Subsystem, ManagerClass);
	}

	// The first editor preview component of InstanceData; null when it has none.
	UInstancedStaticMeshComponent* FindFirstPreview(const UInstancedActorsData& InstanceData)
	{
		UInstancedStaticMeshComponent* Preview = nullptr;
		InstanceData.ForEachEditorPreviewISMC([&Preview](UInstancedStaticMeshComponent& Component)
		{
			Preview = &Component;
			return false;
		});
		return Preview;
	}

	// An EditorPreview world: it gets no world subsystems of the Game/Editor/PIE kind, and it is not a game world. Torn down with the scope.
	class FScopedPreviewWorld
	{
	public:
		explicit FScopedPreviewWorld(const TCHAR* BaseName)
			: World(UWorld::CreateWorld(EWorldType::EditorPreview, /*bInformEngineOfWorld*/false
				, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), BaseName)))
		{
		}

		~FScopedPreviewWorld()
		{
			if (World)
			{
				World->DestroyWorld(/*bInformEngineOfWorld*/false);
				World->RemoveFromRoot();
			}
		}

		UWorld* Get() const
		{
			return World;
		}

	private:
		UWorld* World;
	};

	// A map saved into an asset sandbox folder, so that the folder can be made read-only. The sandbox supplies the mount point and cleans
	// the folder up; the map is written directly, since the editor's dirty-package save does not see a world outside a level editor context.
	class FSavedMapFixture
	{
	public:
		FSavedMapFixture()
			: Sandbox(TEXT("InstancedActorsScriptingTest"))
			, MapName(FTestAssetSandbox::UniqueName(TEXT("Map")))
			, Package(CreatePackage(*(Sandbox.Folder() / MapName)))
			, MapFilename(FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetMapPackageExtension()))
			, Map(MakeUnique<FEditorWorldFixture>(Package, *MapName))
		{
			Map->World().SetFlags(RF_Public | RF_Standalone);
			FSavePackageArgs SaveArgs;
			SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
			SaveArgs.SaveFlags = SAVE_NoError;
			bSaved = UPackage::SavePackage(Package, &Map->World(), *MapFilename, SaveArgs) && FPackageName::DoesPackageExist(Package->GetName());
		}

		~FSavedMapFixture()
		{
			// the world goes before its file
			Map.Reset();
			IFileManager::Get().Delete(*MapFilename);
		}

		bool IsSaved() const
		{
			return bSaved;
		}

		FString Folder() const
		{
			return Sandbox.Folder();
		}

		UWorld& World() const
		{
			return Map->World();
		}

		ULevel* Level() const
		{
			return Map->Level();
		}

	private:
		FTestAssetSandbox Sandbox;
		FString MapName;
		UPackage* Package;
		FString MapFilename;
		TUniquePtr<FEditorWorldFixture> Map;
		bool bSaved = false;
	};

	// Makes Folder read-only for the user, the way a UEFN project marks folders it does not own.
	class FScopedReadOnlyFolder
	{
	public:
		explicit FScopedReadOnlyFolder(const FString& Folder)
		{
			IAssetTools::Get().GetWritableFolderPermissionList()->AddDenyListItem(OwnerName, Folder);
		}
		~FScopedReadOnlyFolder()
		{
			Clear();
		}
		static void Clear()
		{
			IAssetTools::Get().GetWritableFolderPermissionList()->UnregisterOwner(OwnerName);
		}

	private:
		static inline const FName OwnerName = TEXT("InstancedActorsScriptingSpec");
	};
}

BEGIN_DEFINE_SPEC(FInstancedActorsScriptingSpec, "System.Mass.Scripting.InstancedActors"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<UE::InstancedActorsTestSuite::Private::FEditorWorldFixture> Editor;
	TUniquePtr<UE::InstancedActorsTestSuite::Private::FSavedMapFixture> SavedMap;
	TUniquePtr<FTestConsoleVariable> SettingsPresence;

	AActor* SpawnMeshActor(const FVector& Location)
	{
		return Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(Location, FRotator::ZeroRotator);
	}

	UInstancedActorsSubsystem& Subsystem() const
	{
		return *Editor->Subsystem();
	}

	ULevel* Level() const
	{
		return Editor->Level();
	}

	// The scripted add of InstanceTransform into InLevel, passed as given (a null level stays null), with the raise captured; an empty
	// OutRaise means success.
	FInstancedActorsInstanceHandle ScriptedAddAt(UClass* ActorClass, const FTransform& InstanceTransform, ULevel* InLevel, FString& OutRaise
		, TSubclassOf<AInstancedActorsManager> ManagerClass = AInstancedActorsManager::StaticClass())
	{
		FInstancedActorsInstanceHandle Handle;
		OutRaise = UE::InstancedActorsTestSuite::Private::CaptureRaise([&Handle, ActorClass, &InstanceTransform, InLevel, ManagerClass]()
		{
			Handle = UInstancedActorsEditorScriptingLibrary::InstanceActor(ActorClass, InstanceTransform, InLevel, FGameplayTagContainer()
				, ManagerClass);
		});
		return Handle;
	}

	// The scripted add at Location into InLevel, or the fixture's level when null.
	FInstancedActorsInstanceHandle ScriptedAdd(UClass* ActorClass, const FVector& Location, FString& OutRaise, ULevel* InLevel = nullptr
		, TSubclassOf<AInstancedActorsManager> ManagerClass = AInstancedActorsManager::StaticClass())
	{
		return ScriptedAddAt(ActorClass, FTransform(Location), InLevel ? InLevel : Level(), OutRaise, ManagerClass);
	}

	// One scripted mesh instance with its manager, data object and first preview component; IsReady() false after a failed test assert.
	struct FPreviewedInstance
	{
		FInstancedActorsInstanceHandle Handle;
		AInstancedActorsManager* Manager = nullptr;
		UInstancedActorsData* InstanceData = nullptr;
		UInstancedStaticMeshComponent* Preview = nullptr;

		bool IsReady() const
		{
			return Preview != nullptr;
		}
	};

	FPreviewedInstance AddPreviewedInstance()
	{
		FPreviewedInstance Result;
		FString Raise;
		Result.Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0), Raise);
		Result.Manager = Result.Handle.GetManager();
		Result.InstanceData = Result.Handle.GetInstanceActorData();
		if (TestNotNull(TEXT("Manager"), Result.Manager) && TestNotNull(TEXT("Data object"), Result.InstanceData))
		{
			Result.Preview = UE::InstancedActorsTestSuite::Private::FindFirstPreview(*Result.InstanceData);
			TestNotNull(TEXT("Preview component"), Result.Preview);
		}
		return Result;
	}

	// One unlocked scripted instance in a partitioned editor world (replacing Editor), with its manager's cell bounds.
	struct FPartitionedInstance
	{
		FInstancedActorsInstanceHandle Handle;
		AInstancedActorsManager* Manager = nullptr;
		FBox CellBounds = FBox(ForceInit);
	};

	// False, after a test assert, when any step fails.
	bool SetUpPartitionedInstance(FPartitionedInstance& Out)
	{
		Editor.Reset();
		Editor = MakeUnique<UE::InstancedActorsTestSuite::Private::FEditorWorldFixture>(nullptr, NAME_None
			, UWorld::InitializationValues().CreateWorldPartition(true));
		if (!TestTrue(TEXT("Partitioned world"), Editor->World().IsPartitionedWorld()))
		{
			return false;
		}
		FString Raise;
		Out.Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0), Raise);
		Out.Manager = Out.Handle.GetManager();
		if (!TestTrue(TEXT("Added in the partitioned world"), Raise.IsEmpty() && Out.Handle.IsValid()) || !TestNotNull(TEXT("Manager"), Out.Manager))
		{
			return false;
		}
		UE::InstancedActorsTestSuite::Private::SetLockInstanceLocation(*Out.Manager, false);
		// the manager's streaming bounds are its partition cell
		const UActorPartitionSubsystem::FCellCoord CellCoord = UActorPartitionSubsystem::FCellCoord::GetCellCoord(Out.Manager->GetActorLocation()
			, Out.Manager->GetLevel(), Out.Manager->GetGridSize());
		Out.CellBounds = UActorPartitionSubsystem::FCellCoord::GetCellBounds(CellCoord, Out.Manager->GetGridSize());
		return TestTrue(TEXT("Cell bounds are finite"), Out.CellBounds.GetSize().X < HALF_WORLD_MAX);
	}

	FString ScriptedConvertToInstancedActors(const TArray<AActor*>& Actors, ULevel* InLevel, TArray<AInstancedActorsManager*>& OutManagers)
	{
		return UE::InstancedActorsTestSuite::Private::CaptureRaise([&Actors, InLevel, &OutManagers]()
		{
			OutManagers = UInstancedActorsEditorScriptingLibrary::ConvertActorsToInstancedActors(Actors, InLevel);
		});
	}

	FString ScriptedConvertToActors(const TArray<AInstancedActorsManager*>& Managers, ULevel* InLevel, TArray<AActor*>& OutActors)
	{
		return UE::InstancedActorsTestSuite::Private::CaptureRaise([&Managers, InLevel, &OutActors]()
		{
			OutActors = UInstancedActorsEditorScriptingLibrary::ConvertInstancedActorsToActors(Managers, InLevel);
		});
	}

	int32 CountManagers(UWorld& World)
	{
		int32 NumManagers = 0;
		for (TActorIterator<AInstancedActorsManager> It(&World); It; ++It)
		{
			++NumManagers;
		}
		return NumManagers;
	}

	TArray<FTransform> CollectInstanceTransforms(const AInstancedActorsManager& Manager)
	{
		TArray<FTransform> Transforms;
		Manager.ForEachInstance([&Transforms](const FInstancedActorsInstanceHandle&, const FTransform& WorldTransform
			, FInstancedActorsIterationContext&)
		{
			Transforms.Add(WorldTransform);
			return true;
		});
		return Transforms;
	}

	bool ScriptedRemove(const FInstancedActorsInstanceHandle& Handle, FString& OutRaise, bool bDestroyManagerIfEmpty = true)
	{
		bool bResult = false;
		OutRaise = UE::InstancedActorsTestSuite::Private::CaptureRaise([&bResult, &Handle, bDestroyManagerIfEmpty]()
		{
			bResult = UInstancedActorsEditorScriptingLibrary::RemoveActorInstance(Handle, bDestroyManagerIfEmpty);
		});
		return bResult;
	}
END_DEFINE_SPEC(FInstancedActorsScriptingSpec)

void FInstancedActorsScriptingSpec::Define()
{
	using namespace UE::InstancedActorsTestSuite::Private;

	BeforeEach([this]()
	{
		// no class settings are registered for the test actors; the presence check is a test subject of its own
		SettingsPresence = MakeUnique<FTestConsoleVariable>(TEXT("IA.EditorEnforceActorClassSettingsPresence"));
		SettingsPresence->Set(TEXT("0"));
		Editor = MakeUnique<FEditorWorldFixture>();
		TestNotNull(TEXT("Editor world has the Instanced Actors subsystem"), Editor->Subsystem());
	});

	AfterEach([this]()
	{
		Editor.Reset();
		SettingsPresence.Reset();
	});

	Describe(TEXT("Script entries"), [this]()
	{
		It(TEXT("adds and removes through the scripting library, with its liveness check and audit"), [this]()
		{
			FString Raise;
			FInstancedActorsInstanceHandle Handle = ScriptedAddAt(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FTransform(FVector(100.0, 0.0, 0.0)), Level(), Raise);
			TestTrue(TEXT("Add: no raise"), Raise.IsEmpty());
			if (!TestTrue(TEXT("Add: live handle"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle)))
			{
				return;
			}
			TestEqual(TEXT("Audit sees the instance"), UInstancedActorsEditorScriptingLibrary::GetManagerAudit(Handle.GetManager()).NumValidInstances
				, 1);
			AInstancedActorsManager* Manager = Handle.GetManager();
			// the gates run before the engine function: the manager is locked by default
			bool bRemoved = false;
			Raise = CaptureRaise([&bRemoved, &Handle]()
			{
				bRemoved = UInstancedActorsEditorScriptingLibrary::RemoveActorInstance(Handle);
			});
			TestTrue(TEXT("Locked: raise"), Raise.Contains(TEXT("lock_instance_location")));
			TestFalse(TEXT("Locked: false"), bRemoved);
			TestTrue(TEXT("Locked: instance kept"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
			SetLockInstanceLocation(*Manager, false);
			Raise = CaptureRaise([&bRemoved, &Handle]()
			{
				bRemoved = UInstancedActorsEditorScriptingLibrary::RemoveActorInstance(Handle);
			});
			TestTrue(TEXT("Remove: no raise"), Raise.IsEmpty() && bRemoved);
			TestFalse(TEXT("Removed"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
			TestFalse(TEXT("Emptied manager destroyed by default"), IsValid(Manager));
		});

		It(TEXT("raises for a level without a world"), [this]()
		{
			ULevel* Homeless = NewObject<ULevel>(GetTransientPackage(), NAME_None, RF_Transient);
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAddAt(AInstancedActorsScriptingTestMeshActor::StaticClass(), FTransform::Identity
				, Homeless, Raise);
			TestTrue(TEXT("Raise names the world"), Raise.Contains(TEXT("has no world")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("add raises for a world without the subsystem"), [this]()
		{
			FScopedPreviewWorld Preview(TEXT("InstancedActorsScriptingToolsetPreviewWorld"));
			UWorld* PreviewWorld = Preview.Get();
			if (!TestNotNull(TEXT("Preview world"), PreviewWorld))
			{
				return;
			}
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAddAt(AInstancedActorsScriptingTestMeshActor::StaticClass(), FTransform::Identity
				, PreviewWorld->PersistentLevel, Raise);
			TestTrue(TEXT("Raise names the subsystem"), Raise.Contains(TEXT("has no Instanced Actors subsystem")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("remove raises for a world without the subsystem"), [this]()
		{
			FScopedPreviewWorld Preview(TEXT("InstancedActorsScriptingToolsetPreviewWorld"));
			UWorld* PreviewWorld = Preview.Get();
			if (!TestNotNull(TEXT("Preview world"), PreviewWorld))
			{
				return;
			}
			AInstancedActorsManager* PreviewManager = PreviewWorld->SpawnActor<AInstancedActorsManager>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Preview manager"), PreviewManager))
			{
				return;
			}
			UInstancedActorsData& PreviewData = PreviewManager->GetOrCreateActorInstanceData(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FInstancedActorsTagSet(), /*bCreateEditorPreviewISMCs*/false);
			const FInstancedActorsInstanceHandle PreviewInstance = PreviewData.AddInstance(FTransform::Identity, /*bWorldSpace*/true);
			if (!TestTrue(TEXT("Preview instance"), PreviewInstance.IsValid()))
			{
				return;
			}
			// unlocked, so that the missing subsystem is the refusal reached
			SetLockInstanceLocation(*PreviewManager, false);
			bool bRemoved = false;
			const FString Raise = CaptureRaise([&bRemoved, &PreviewInstance]()
			{
				bRemoved = UInstancedActorsEditorScriptingLibrary::RemoveActorInstance(PreviewInstance);
			});
			TestTrue(TEXT("Raise names the subsystem"), Raise.Contains(TEXT("has no Instanced Actors subsystem")));
			TestFalse(TEXT("Returns false"), bRemoved);
			TestTrue(TEXT("Instance kept"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(PreviewInstance));
		});
	});

	Describe(TEXT("InstanceActor"), [this]()
	{
		It(TEXT("raises for a null level"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAddAt(AInstancedActorsScriptingTestMeshActor::StaticClass(), FTransform::Identity
				, nullptr, Raise);
			TestTrue(TEXT("Raise names the level"), Raise.Contains(TEXT("Level is None")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("adds through the subsystem of the level's own world"), [this]()
		{
			UWorld* OtherWorld = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld*/false
				, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("InstancedActorsScriptingOtherWorld")));
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, OtherWorld->PersistentLevel);
			const AInstancedActorsManager* Manager = Handle.GetManager();
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestTrue(TEXT("Manager in the other world"), Manager && Manager->GetWorld() == OtherWorld);
			TestEqual(TEXT("No manager in this world"), CountManagers(Editor->World()), 0);
			OtherWorld->DestroyWorld(/*bInformEngineOfWorld*/false);
			OtherWorld->RemoveFromRoot();
		});

		It(TEXT("raises for a game world"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world fixture"), Game.IsReady()))
			{
				return;
			}
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, Game.Wrapper.GetTestWorld()->PersistentLevel);
			TestTrue(TEXT("Raise names the game world"), Raise.Contains(TEXT("game world")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("raises for a null class"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(nullptr, FVector::ZeroVector, Raise);
			TestTrue(TEXT("Raise names the class"), Raise.Contains(TEXT("ActorClass is None")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("raises for a null manager class once the project default is cleared"), [this]()
		{
			SetDefaultManagerClass(Subsystem(), nullptr);
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, nullptr, nullptr);
			SetDefaultManagerClass(Subsystem(), AInstancedActorsManager::StaticClass());
			TestTrue(TEXT("Raise names the manager class"), Raise.Contains(TEXT("ManagerClass is None")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("raises for an abstract manager class"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, nullptr, AInstancedActorsScriptingTestAbstractManager::StaticClass());
			TestTrue(TEXT("Raise names the manager class"), Raise.Contains(TEXT("Manager class")) && Raise.Contains(TEXT("abstract")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a deprecated manager class"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, nullptr, ADEPRECATED_InstancedActorsScriptingTestManager::StaticClass());
			TestTrue(TEXT("Raise names the manager class"), Raise.Contains(TEXT("Manager class")) && Raise.Contains(TEXT("deprecated")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a locked level"), [this]()
		{
			Level()->bLocked = true;
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise);
			Level()->bLocked = false;
			TestTrue(TEXT("Raise names the lock"), Raise.Contains(TEXT("is locked")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("raises for a class without settings at enforcement level 2"), [this]()
		{
			SettingsPresence->Set(TEXT("2"));
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise);
			TestTrue(TEXT("Raise names the registry"), Raise.Contains(TEXT("ActorClassSettingsRegistry")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("warns and succeeds for a class without settings at enforcement level 1"), [this]()
		{
			SettingsPresence->Set(TEXT("1"));
			AddExpectedMessage(TEXT("doesn't have a matching class or super class ")
				TEXT("entry"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise);
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestTrue(TEXT("Handle valid"), Handle.IsValid());
		});

		It(TEXT("raises for a zero-scale transform"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAddAt(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector), Level(), Raise);
			TestTrue(TEXT("Raise names the scale"), Raise.Contains(TEXT("Scale must be non-zero")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("skips the write-access check for a never-saved map"), [this]()
		{
			// the Editor fixture's world is never saved
			FString Raise;
			const FInstancedActorsInstanceHandle Unsaved = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise);
			TestTrue(TEXT("Never-saved map passes"), Raise.IsEmpty() && Unsaved.IsValid());
		});

		It(TEXT("keeps a caller's open transaction and its record when it refuses"), [this]()
		{
			AActor* Marker = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(900.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Marker actor"), Marker) || !TestNotNull(TEXT("Transactor"), GEditor->Trans.Get()))
			{
				return;
			}
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();
			FString Raise;
			FInstancedActorsInstanceHandle Handle;
			bool bTransactionStillOpen = false;
			{
				FScopedTransaction Outer(NSLOCTEXT("InstancedActorsScriptingTest", "OuterAddTransaction", "Outer"));
				// the caller's own edit, so its record is not empty
				Marker->Modify();
				Marker->SetActorLocation(FVector(950.0, 0.0, 0.0));
				// the zero scale is refused before the function opens a transaction of its own; the caller's stays open and keeps its record
				Handle = ScriptedAddAt(AInstancedActorsScriptingTestMeshActor::StaticClass()
					, FTransform(FQuat::Identity, FVector(100.0, 0.0, 0.0), FVector::ZeroVector), Level(), Raise);
				bTransactionStillOpen = GEditor->IsTransactionActive();
			}
			TestFalse(TEXT("Refused"), Raise.IsEmpty() || Handle.IsValid());
			TestTrue(TEXT("The caller's transaction stayed open"), bTransactionStillOpen);
			TestEqual(TEXT("The caller's record was kept"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore + 1);
			TestTrue(TEXT("Undo restores the caller's edit"), GEditor->UndoTransaction());
			TestTrue(TEXT("Marker back"), Marker->GetActorLocation().Equals(FVector(900.0, 0.0, 0.0)));
		});

		It(TEXT("raises for a full data object in the cell's manager before the plugin add, leaving the undo stack alone"), [this]()
		{
			// the empty actor's data has no preview components to grow
			FString Raise;
			const FInstancedActorsInstanceHandle Seed = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(300.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* Data = Seed.GetInstanceActorData();
			if (!TestNotNull(TEXT("Data object"), Data) || !TestNotNull(TEXT("Transactor"), GEditor->Trans.Get()))
			{
				return;
			}
			FillDataObject(*Data);
			const int32 SlotsBefore = Data->GetNumInstances();
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();
			// no ensure expected: the refusal fires before the plugin's AddInstance
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(310.0, 0.0, 0.0)
				, Raise);
			TestTrue(TEXT("Raise names the limit"), Raise.Contains(TEXT("use a smaller IA grid")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
			TestEqual(TEXT("No slot added"), Data->GetNumInstances(), SlotsBefore);
			TestEqual(TEXT("No second manager"), CountManagers(Editor->World()), 1);
			TestEqual(TEXT("Refusal leaves the undo stack alone"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore);

			// a different class lands in its own data object of the same manager
			const FInstancedActorsInstanceHandle Other = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(310.0, 0.0, 0.0)
				, Raise);
			TestTrue(TEXT("Another class: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("Another class: handle"), Other.IsValid());
			TestTrue(TEXT("Another class: same manager"), Other.GetManager() == Seed.GetManager());
		});

		It(TEXT("matches the data object by tag set: a full untagged one does not refuse a tagged add of the class"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Seed = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(300.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* Data = Seed.GetInstanceActorData();
			if (!TestNotNull(TEXT("Data object"), Data))
			{
				return;
			}
			FillDataObject(*Data);
			// registered for the process; re-registering the same name on a later run is a no-op
			const FGameplayTag Marker = UGameplayTagsManager::Get().AddNativeGameplayTag(TEXT("InstancedActors.ScriptingTest.Marker"));
			FGameplayTagContainer Tags;
			Tags.AddTag(Marker);
			FInstancedActorsInstanceHandle Tagged;
			Raise = CaptureRaise([this, &Tagged, &Tags]()
			{
				Tagged = UInstancedActorsEditorScriptingLibrary::InstanceActor(AInstancedActorsScriptingTestEmptyActor::StaticClass()
					, FTransform(FVector(310.0, 0.0, 0.0)), Level(), Tags, AInstancedActorsManager::StaticClass());
			});
			TestTrue(TEXT("Tagged add: no raise"), Raise.IsEmpty());
			if (!TestTrue(TEXT("Tagged add: handle"), Tagged.IsValid()))
			{
				return;
			}
			TestTrue(TEXT("Tagged add: same manager"), Tagged.GetManager() == Seed.GetManager());
			TestTrue(TEXT("Tagged add: its own data object"), Tagged.GetInstanceActorData() != Data);
			TestTrue(TEXT("Tagged add: the tag selected it"), Tagged.GetInstanceActorDataChecked().GetAdditionalTags().GetTags().HasTagExact(Marker));

			// the tagged data object is full now, so the tagged add is refused as well
			FillDataObject(Tagged.GetInstanceActorDataChecked());
			FInstancedActorsInstanceHandle Second;
			Raise = CaptureRaise([this, &Second, &Tags]()
			{
				Second = UInstancedActorsEditorScriptingLibrary::InstanceActor(AInstancedActorsScriptingTestEmptyActor::StaticClass()
					, FTransform(FVector(320.0, 0.0, 0.0)), Level(), Tags, AInstancedActorsManager::StaticClass());
			});
			TestTrue(TEXT("Second tagged add: raise names the limit"), Raise.Contains(TEXT("use a smaller IA grid")));
			TestFalse(TEXT("Second tagged add: no handle"), Second.IsValid());
		});

		It(TEXT("names the removed slots and the recycling switch for a full data object with removed slots, and recycles one when on"), [this]()
		{
			FTestConsoleVariable Recycling(TEXT("IA.RecycleInvalidInstances"));
			Recycling.Set(TEXT("0"));
			FString Raise;
			const FInstancedActorsInstanceHandle Seed = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(300.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* Data = Seed.GetInstanceActorData();
			AInstancedActorsManager* Manager = Seed.GetManager();
			if (!TestNotNull(TEXT("Data object"), Data) || !TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			FillDataObject(*Data);
			if (!TestTrue(TEXT("Seed removed"), Manager->RemoveActorInstance(Seed)))
			{
				return;
			}
			const int32 SlotsBefore = Data->GetNumInstances();
			const int32 ValidBefore = Manager->GetNumValidInstances();
			const FInstancedActorsInstanceHandle Refused = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass()
				, FVector(310.0, 0.0, 0.0), Raise);
			TestTrue(TEXT("Raise names the removed slots and the switch")
				, Raise.Contains(TEXT("removed slots")) && Raise.Contains(TEXT("IA.RecycleInvalidInstances")));
			TestFalse(TEXT("No handle"), Refused.IsValid());
			TestEqual(TEXT("No slot added"), Data->GetNumInstances(), SlotsBefore);

			Recycling.Set(TEXT("1"));
			const FInstancedActorsInstanceHandle Recycled = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass()
				, FVector(310.0, 0.0, 0.0), Raise);
			TestTrue(TEXT("Recycling on: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("Recycling on: handle"), Recycled.IsValid());
			TestEqual(TEXT("Recycling on: the removed slot was reused"), Data->GetNumInstances(), SlotsBefore);
			TestEqual(TEXT("Recycling on: one more live instance"), Manager->GetNumValidInstances(), ValidBefore + 1);
		});

		// the plugin's own refusal inside InstanceActor's transaction ("Could not add an instance") is untested: after the up-front checks it
		// takes a cell manager on disk but not loaded, so a saved, partially loaded World Partition map, which the fixtures do not build
		It(TEXT("keeps a caller's open transaction and its record when it refuses a full data object"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Seed = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* Data = Seed.GetInstanceActorData();
			AActor* Marker = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(900.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Data object"), Data) || !TestNotNull(TEXT("Marker actor"), Marker)
				|| !TestNotNull(TEXT("Transactor"), GEditor->Trans.Get()))
			{
				return;
			}
			FillDataObject(*Data);
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();
			FInstancedActorsInstanceHandle Handle;
			bool bTransactionStillOpen = false;
			{
				FScopedTransaction Outer(NSLOCTEXT("InstancedActorsScriptingTest", "OuterFullAddTransaction", "Outer"));
				// the caller's own edit, so its record is not empty
				Marker->Modify();
				Marker->SetActorLocation(FVector(950.0, 0.0, 0.0));
				Handle = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(100.0, 0.0, 0.0), Raise);
				bTransactionStillOpen = GEditor->IsTransactionActive();
			}
			TestTrue(TEXT("Refused"), Raise.Contains(TEXT("use a smaller IA grid")) && !Handle.IsValid());
			TestTrue(TEXT("The caller's transaction stayed open"), bTransactionStillOpen);
			TestEqual(TEXT("The caller's record was kept"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore + 1);
			TestTrue(TEXT("Undo restores the caller's edit"), GEditor->UndoTransaction());
			TestTrue(TEXT("Marker back"), Marker->GetActorLocation().Equals(FVector(900.0, 0.0, 0.0)));
		});

		It(TEXT("raises for a begun-play manager in the cell, in an editor world"), [this]()
		{
			// spawned by hand: the only manager of its class in the level, which is what the non-partitioned lookup matches on
			AInstancedActorsManager* Manager = Editor->World().SpawnActor<AInstancedActorsScriptingTestBegunPlayManager>(FVector::ZeroVector
				, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestNotNull(TEXT("Transactor"), GEditor->Trans.Get()))
			{
				return;
			}
			Manager->DispatchBeginPlay();
			if (!TestTrue(TEXT("Manager has begun play"), Manager->HasActorBegunPlay()))
			{
				return;
			}
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			TestTrue(TEXT("Raise names begun play"), Raise.Contains(TEXT("begun play")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
			TestTrue(TEXT("No data object added"), Manager->GetAllInstanceData().IsEmpty());
			TestEqual(TEXT("No second manager"), CountManagers(Editor->World()), 1);
			TestEqual(TEXT("Refusal leaves the undo stack alone"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore);
		});

		It(TEXT("raises for a level without a World Partition of its own in a World Partition world"), [this]()
		{
			Editor.Reset();
			Editor = MakeUnique<FEditorWorldFixture>(nullptr, NAME_None, UWorld::InitializationValues().CreateWorldPartition(true));
			if (!TestTrue(TEXT("Partitioned world"), Editor->World().IsPartitionedWorld()))
			{
				return;
			}
			// a second, non-partitioned world's level owned by the partitioned world for the call: the shape of a level instance being
			// edited, whose level belongs to its own asset but reports the editing world
			FEditorWorldFixture Plain;
			ULevel* BorrowedLevel = Plain.Level();
			if (!TestNull(TEXT("BorrowedLevel has no world partition"), BorrowedLevel->GetWorldPartition()))
			{
				return;
			}
			FString Raise;
			FInstancedActorsInstanceHandle Handle;
			{
				UWorld* const OwnerBefore = BorrowedLevel->OwningWorld;
				BorrowedLevel->OwningWorld = &Editor->World();
				ON_SCOPE_EXIT
				{
					BorrowedLevel->OwningWorld = OwnerBefore;
				};
				Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0), Raise, BorrowedLevel);
			}
			TestTrue(TEXT("Raise names the level and World Partition")
				, Raise.Contains(BorrowedLevel->GetPathName()) && Raise.Contains(TEXT("World Partition")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
			TestEqual(TEXT("No manager in the level's own world"), CountManagers(Plain.World()), 0);
		});

		It(TEXT("spawns no manager for a refused add"), [this]()
		{
			// the refusal fires before the plugin add, which is what spawns the manager
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAddAt(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector), Level(), Raise);
			TestFalse(TEXT("Refused"), Raise.IsEmpty());
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for an abstract class"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AController::StaticClass(), FVector::ZeroVector, Raise);
			TestTrue(TEXT("Raise names the class"), Raise.Contains(TEXT("abstract or deprecated")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a deprecated class"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(ADEPRECATED_InstancedActorsScriptingTestActor::StaticClass()
				, FVector::ZeroVector, Raise);
			TestTrue(TEXT("Raise names the class"), Raise.Contains(TEXT("abstract or deprecated")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a transform with NaN"), [this]()
		{
			// ENABLE_NAN_DIAGNOSTIC builds log an Error when the NaN value is constructed
			AddExpectedMessage(TEXT("contains NaN"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1);
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAddAt(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FTransform(FQuat::Identity, FVector(NAN, 0.0, 0.0)), Level(), Raise);
			TestTrue(TEXT("Raise names NaN"), Raise.Contains(TEXT("NaN")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a transform with a non-normalized rotation"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAddAt(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FTransform(FQuat(0.0, 0.0, 0.0, 2.0), FVector::ZeroVector), Level(), Raise);
			TestTrue(TEXT("Raise names the rotation"), Raise.Contains(TEXT("not a normalized quaternion")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

	});

	Describe(TEXT("Read-only map"), [this]()
	{
		BeforeEach([this]()
		{
			Editor.Reset();
			SavedMap = MakeUnique<FSavedMapFixture>();
		});

		AfterEach([this]()
		{
			SavedMap.Reset();
		});

		It(TEXT("refuses an add"), [this]()
		{
			if (!TestTrue(TEXT("Map saved"), SavedMap->IsSaved()))
			{
				return;
			}
			FScopedReadOnlyFolder ReadOnly(SavedMap->Folder());
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, SavedMap->Level());
			TestTrue(TEXT("Raise names the map"), Raise.Contains(TEXT("is read-only")));
			TestFalse(TEXT("No handle"), Handle.IsValid());
		});

		It(TEXT("refuses a remove"), [this]()
		{
			if (!TestTrue(TEXT("Map saved"), SavedMap->IsSaved()))
			{
				return;
			}
			FString Raise;
			const FInstancedActorsInstanceHandle Added = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, SavedMap->Level());
			if (!TestTrue(TEXT("Writable: added"), Raise.IsEmpty() && Added.IsValid()))
			{
				return;
			}
			SetLockInstanceLocation(*Added.GetManager(), false);
			FScopedReadOnlyFolder ReadOnly(SavedMap->Folder());
			TestFalse(TEXT("Remove refused"), ScriptedRemove(Added, Raise));
			TestTrue(TEXT("Raise names the map"), Raise.Contains(TEXT("is read-only")));
			TestTrue(TEXT("Instance untouched"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Added));
		});

		It(TEXT("refuses a duplicate"), [this]()
		{
			if (!TestTrue(TEXT("Map saved"), SavedMap->IsSaved()))
			{
				return;
			}
			FString Raise;
			const FInstancedActorsInstanceHandle Added = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, SavedMap->Level());
			if (!TestTrue(TEXT("Writable: added"), Raise.IsEmpty() && Added.IsValid()))
			{
				return;
			}
			SetLockInstanceLocation(*Added.GetManager(), false);
			FScopedReadOnlyFolder ReadOnly(SavedMap->Folder());
			FInstancedActorsInstanceHandle Duplicate;
			Raise = CaptureRaise([&Duplicate, &Added]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Added);
			});
			TestFalse(TEXT("Duplicate refused"), Duplicate.IsValid());
			TestTrue(TEXT("Raise names the map"), Raise.Contains(TEXT("is read-only")));
			TestEqual(TEXT("Nothing added"), Added.GetManager()->GetNumValidInstances(), 1);
		});

		It(TEXT("refuses a move"), [this]()
		{
			if (!TestTrue(TEXT("Map saved"), SavedMap->IsSaved()))
			{
				return;
			}
			FString Raise;
			const FInstancedActorsInstanceHandle Added = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, SavedMap->Level());
			if (!TestTrue(TEXT("Writable: added"), Raise.IsEmpty() && Added.IsValid()))
			{
				return;
			}
			SetLockInstanceLocation(*Added.GetManager(), false);
			FScopedReadOnlyFolder ReadOnly(SavedMap->Folder());
			bool bMoved = false;
			Raise = CaptureRaise([&bMoved, &Added]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Added, FTransform(FVector(10.0, 0.0, 0.0))
					, /*bWorldSpace*/true);
			});
			TestFalse(TEXT("Move refused"), bMoved);
			TestTrue(TEXT("Raise names the map"), Raise.Contains(TEXT("is read-only")));
		});

		It(TEXT("refuses converting actors to instances"), [this]()
		{
			if (!TestTrue(TEXT("Map saved"), SavedMap->IsSaved()))
			{
				return;
			}
			AActor* Actor = SavedMap->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(500.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			FScopedReadOnlyFolder ReadOnly(SavedMap->Folder());
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			TestTrue(TEXT("Raise names the map"), Raise.Contains(TEXT("is read-only")));
			TestTrue(TEXT("Actor untouched"), IsValid(Actor));
			TestTrue(TEXT("No result"), Managers.IsEmpty());
		});

		It(TEXT("refuses converting instances to actors"), [this]()
		{
			if (!TestTrue(TEXT("Map saved"), SavedMap->IsSaved()))
			{
				return;
			}
			FString Raise;
			const FInstancedActorsInstanceHandle Added = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector::ZeroVector
				, Raise, SavedMap->Level());
			if (!TestTrue(TEXT("Writable: added"), Raise.IsEmpty() && Added.IsValid()))
			{
				return;
			}
			FScopedReadOnlyFolder ReadOnly(SavedMap->Folder());
			TArray<AActor*> Actors;
			Raise = ScriptedConvertToActors({ Added.GetManager() }, nullptr, Actors);
			TestTrue(TEXT("Raise names the map"), Raise.Contains(TEXT("is read-only")));
			TestTrue(TEXT("Manager untouched"), IsValid(Added.GetManager()));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});
	});

	Describe(TEXT("RemoveActorInstance"), [this]()
	{
		It(TEXT("removes an instance of an unlocked manager and destroys the emptied manager"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			SetLockInstanceLocation(*Manager, false);

			TestTrue(TEXT("Removed"), ScriptedRemove(Handle, Raise));
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestFalse(TEXT("Handle no longer live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
			TestFalse(TEXT("Emptied manager destroyed"), IsValid(Manager));
		});

		It(TEXT("lets a C++ caller remove from a locked manager, as PCG's managed resources do"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			// locked by default; no script frame: the plain C++ call
			TestTrue(TEXT("Removed"), Subsystem().RemoveActorInstance(Handle, /*bDestroyManagerIfEmpty*/false));
			TestFalse(TEXT("Handle no longer live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
		});

		It(TEXT("raises for a handle whose manager is destroyed"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			TestTrue(TEXT("Manager destroyed"), Editor->World().DestroyActor(Manager));
			TestFalse(TEXT("Returns false"), ScriptedRemove(Handle, Raise));
			TestTrue(TEXT("Raise names the manager"), Raise.Contains(TEXT("manager is gone")));
		});

		It(TEXT("IsLiveInstance is false once the manager is destroyed"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager)
				|| !TestTrue(TEXT("Live before"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle)))
			{
				return;
			}
			TestTrue(TEXT("Manager destroyed"), Editor->World().DestroyActor(Manager));
			// the data object is still reachable through the handle until garbage collection; the manager decides
			TestTrue(TEXT("Data object still resolves"), Handle.IsValid());
			TestFalse(TEXT("Not live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
		});

		It(TEXT("keeps the manager when asked to"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			SetLockInstanceLocation(*Manager, false);
			TestTrue(TEXT("Removed"), ScriptedRemove(Handle, Raise, /*bDestroyManagerIfEmpty*/false));
			TestTrue(TEXT("Manager kept"), IsValid(Manager));
			TestEqual(TEXT("No live instances"), Manager->GetNumValidInstances(), 0);
		});

		It(TEXT("raises for a default handle"), [this]()
		{
			FString Raise;
			TestFalse(TEXT("Returns false"), ScriptedRemove(FInstancedActorsInstanceHandle(), Raise));
			TestTrue(TEXT("Raise names the handle"), Raise.Contains(TEXT("does not name a live instance")));
		});

		It(TEXT("raises for an instance removed twice"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			SetLockInstanceLocation(*Manager, false);
			TestTrue(TEXT("First removal"), ScriptedRemove(Handle, Raise, /*bDestroyManagerIfEmpty*/false));
			TestFalse(TEXT("Second removal returns false"), ScriptedRemove(Handle, Raise, /*bDestroyManagerIfEmpty*/false));
			TestTrue(TEXT("Raise names the handle"), Raise.Contains(TEXT("does not name a live instance")));
		});

		It(TEXT("raises for a locked manager, the default"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			TestFalse(TEXT("Returns false"), ScriptedRemove(Handle, Raise));
			TestTrue(TEXT("Raise names the lock"), Raise.Contains(TEXT("lock_instance_location")));
			TestTrue(TEXT("Instance untouched"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
		});

		It(TEXT("raises for a game-world manager"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world fixture"), Game.IsReady()))
			{
				return;
			}
			SetLockInstanceLocation(*Game.Manager, false);
			FString Raise;
			TestFalse(TEXT("Returns false"), ScriptedRemove(Game.Handle, Raise));
			TestTrue(TEXT("Raise names the game world"), Raise.Contains(TEXT("game world")));
			TestTrue(TEXT("Instance untouched"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Game.Handle));
		});
	});

	Describe(TEXT("SetInstanceTransform"), [this]()
	{
		It(TEXT("moves an instance in world and manager space with its preview"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			UInstancedActorsData* InstanceData = Handle.GetInstanceActorData();
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestNotNull(TEXT("Data object"), InstanceData))
			{
				return;
			}
			SetLockInstanceLocation(*Manager, false);
			UInstancedStaticMeshComponent* Preview = FindFirstPreview(*InstanceData);
			if (!TestNotNull(TEXT("Preview component"), Preview))
			{
				return;
			}
			// world space
			const FTransform WorldTarget(FVector(300.0, 0.0, 0.0));
			bool bMoved = false;
			Raise = CaptureRaise([&bMoved, &Handle, &WorldTarget]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Handle, WorldTarget, /*bWorldSpace*/true);
			});
			TestTrue(TEXT("World-space move: no raise"), Raise.IsEmpty() && bMoved);
			TestTrue(TEXT("Stored transform is manager-relative")
				, InstanceData->InstanceTransforms[Handle.GetIndex()].Equals(WorldTarget.GetRelativeTransform(Manager->GetActorTransform())));
			FTransform PreviewWorld;
			Preview->GetInstanceTransform(Handle.GetIndex(), PreviewWorld, /*bWorldSpace*/true);
			TestTrue(TEXT("Preview moved (world)"), PreviewWorld.GetLocation().Equals(WorldTarget.GetLocation()));

			// manager space
			const FTransform LocalTarget(FVector(0.0, 400.0, 0.0));
			Raise = CaptureRaise([&bMoved, &Handle, &LocalTarget]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Handle, LocalTarget, /*bWorldSpace*/false);
			});
			TestTrue(TEXT("Manager-space move: no raise"), Raise.IsEmpty() && bMoved);
			TestTrue(TEXT("Stored transform is the given one"), InstanceData->InstanceTransforms[Handle.GetIndex()].Equals(LocalTarget));
			Preview->GetInstanceTransform(Handle.GetIndex(), PreviewWorld, /*bWorldSpace*/true);
			TestTrue(TEXT("Preview moved (manager space)")
				, PreviewWorld.GetLocation().Equals((LocalTarget * Manager->GetActorTransform()).GetLocation()));
		});

		It(TEXT("raises for a locked manager, the default"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Mesh = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* MeshData = Mesh.GetInstanceActorData();
			if (!TestNotNull(TEXT("Mesh data"), MeshData))
			{
				return;
			}
			const FTransform Original = MeshData->InstanceTransforms[Mesh.GetIndex()];
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();
			bool bMoved = true;
			Raise = CaptureRaise([&bMoved, &Mesh]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Mesh, FTransform(FVector(300.0, 0.0, 0.0))
					, /*bWorldSpace*/true);
			});
			TestFalse(TEXT("Returns false"), bMoved);
			TestTrue(TEXT("Raise names the lock"), Raise.Contains(TEXT("lock_instance_location")));
			TestTrue(TEXT("Transform untouched"), MeshData->InstanceTransforms[Mesh.GetIndex()].Equals(Original));
			TestEqual(TEXT("Refusal leaves the undo stack alone"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore);
		});

		It(TEXT("raises for a zero scale"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Mesh = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* MeshData = Mesh.GetInstanceActorData();
			if (!TestNotNull(TEXT("Manager"), Mesh.GetManager()) || !TestNotNull(TEXT("Mesh data"), MeshData))
			{
				return;
			}
			SetLockInstanceLocation(*Mesh.GetManager(), false);
			const FTransform Original = MeshData->InstanceTransforms[Mesh.GetIndex()];
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();
			bool bMoved = true;
			Raise = CaptureRaise([&bMoved, &Mesh]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Mesh
					, FTransform(FQuat::Identity, FVector(300.0, 0.0, 0.0), FVector::ZeroVector), /*bWorldSpace*/true);
			});
			TestFalse(TEXT("Returns false"), bMoved);
			TestTrue(TEXT("Raise names the scale"), Raise.Contains(TEXT("Scale must be non-zero")));
			TestTrue(TEXT("Transform untouched"), MeshData->InstanceTransforms[Mesh.GetIndex()].Equals(Original));
			TestEqual(TEXT("Refusal leaves the undo stack alone"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore);
		});

		It(TEXT("raises for a default handle"), [this]()
		{
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();
			bool bMoved = true;
			const FString Raise = CaptureRaise([&bMoved]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(FInstancedActorsInstanceHandle()
					, FTransform(FVector(300.0, 0.0, 0.0))
					, /*bWorldSpace*/true);
			});
			TestFalse(TEXT("Returns false"), bMoved);
			TestTrue(TEXT("Raise names the handle"), Raise.Contains(TEXT("does not name a live instance")));
			TestEqual(TEXT("Refusal leaves the undo stack alone"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore);
		});

		It(TEXT("raises for a removed slot"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Empty = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(200.0, 0.0, 0.0)
				, Raise);
			if (!TestNotNull(TEXT("Manager"), Empty.GetManager()))
			{
				return;
			}
			SetLockInstanceLocation(*Empty.GetManager(), false);
			TestTrue(TEXT("Removed"), ScriptedRemove(Empty, Raise, /*bDestroyManagerIfEmpty*/false));
			bool bMoved = true;
			Raise = CaptureRaise([&bMoved, &Empty]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Empty, FTransform(FVector(300.0, 0.0, 0.0))
					, /*bWorldSpace*/true);
			});
			TestFalse(TEXT("Returns false"), bMoved);
			TestTrue(TEXT("Raise names the instance"), Raise.Contains(TEXT("is not a live instance of")));
		});

		It(TEXT("raises for a locked level"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			if (!TestNotNull(TEXT("Manager"), Handle.GetManager()))
			{
				return;
			}
			SetLockInstanceLocation(*Handle.GetManager(), false);
			Level()->bLocked = true;
			bool bMoved = true;
			Raise = CaptureRaise([&bMoved, &Handle]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Handle, FTransform(FVector(300.0, 0.0, 0.0))
					, /*bWorldSpace*/true);
			});
			Level()->bLocked = false;
			TestFalse(TEXT("Returns false"), bMoved);
			TestTrue(TEXT("Raise names the lock"), Raise.Contains(TEXT("is locked")));
		});

		It(TEXT("raises for a transform with NaN"), [this]()
		{
			// ENABLE_NAN_DIAGNOSTIC builds log an Error when the NaN value is constructed
			AddExpectedMessage(TEXT("contains NaN"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1);
			FString Raise;
			const FInstancedActorsInstanceHandle Mesh = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* MeshData = Mesh.GetInstanceActorData();
			if (!TestNotNull(TEXT("Manager"), Mesh.GetManager()) || !TestNotNull(TEXT("Mesh data"), MeshData))
			{
				return;
			}
			SetLockInstanceLocation(*Mesh.GetManager(), false);
			const FTransform Original = MeshData->InstanceTransforms[Mesh.GetIndex()];
			bool bMoved = true;
			Raise = CaptureRaise([&bMoved, &Mesh]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Mesh
					, FTransform(FQuat::Identity, FVector(300.0, 0.0, 0.0), FVector(NAN, 1.0, 1.0)), /*bWorldSpace*/true);
			});
			TestFalse(TEXT("Returns false"), bMoved);
			TestTrue(TEXT("Raise names NaN"), Raise.Contains(TEXT("NaN")));
			TestTrue(TEXT("Transform untouched"), MeshData->InstanceTransforms[Mesh.GetIndex()].Equals(Original));
		});

		It(TEXT("raises for a transform with a non-normalized rotation"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Mesh = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* MeshData = Mesh.GetInstanceActorData();
			if (!TestNotNull(TEXT("Manager"), Mesh.GetManager()) || !TestNotNull(TEXT("Mesh data"), MeshData))
			{
				return;
			}
			SetLockInstanceLocation(*Mesh.GetManager(), false);
			const FTransform Original = MeshData->InstanceTransforms[Mesh.GetIndex()];
			bool bMoved = true;
			Raise = CaptureRaise([&bMoved, &Mesh]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Mesh
					, FTransform(FQuat(0.0, 0.0, 0.0, 2.0), FVector(300.0, 0.0, 0.0)), /*bWorldSpace*/true);
			});
			TestFalse(TEXT("Returns false"), bMoved);
			TestTrue(TEXT("Raise names the rotation"), Raise.Contains(TEXT("not a normalized quaternion")));
			TestTrue(TEXT("Transform untouched"), MeshData->InstanceTransforms[Mesh.GetIndex()].Equals(Original));
		});

		It(TEXT("names the first refusal in the viewport's order"), [this]()
		{
			// ENABLE_NAN_DIAGNOSTIC builds log an Error when the NaN value is constructed
			AddExpectedMessage(TEXT("contains NaN"), ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, -1);
			const FPreviewedInstance Instance = AddPreviewedInstance();
			if (!Instance.IsReady())
			{
				return;
			}
			AInstancedActorsManager* Manager = Instance.Manager;
			// a second instance removed through the plugin: a dead slot on a live manager
			const FInstancedActorsInstanceHandle Removed = Instance.InstanceData->AddInstance(FTransform(FVector(200.0, 0.0, 0.0))
				, /*bWorldSpace*/true);
			if (!TestTrue(TEXT("Second slot removed"), Removed.IsValid() && Instance.InstanceData->RemoveInstance(Removed)))
			{
				return;
			}
			const FTransform ZeroScale(FQuat::Identity, FVector(300.0, 0.0, 0.0), FVector::ZeroVector);
			auto MoveRaise = [](const FInstancedActorsInstanceHandle& Handle, const FTransform& Transform)
			{
				return CaptureRaise([&Handle, &Transform]()
				{
					UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Handle, Transform, /*bWorldSpace*/true);
				});
			};
			// a locked manager with a zero scale and a dead slot: the lock is what is reported
			TestTrue(TEXT("Lock first"), MoveRaise(Removed, ZeroScale).Contains(TEXT("locks instance locations")));
			SetLockInstanceLocation(*Manager, false);
			// a NaN location far outside the bounds: NaN is what is reported, the bounds test never sees it
			const FTransform NaNFarAway(FQuat::Identity, FVector(1.0e9, std::numeric_limits<double>::quiet_NaN(), 0.0));
			TestTrue(TEXT("NaN before bounds"), MoveRaise(Removed, NaNFarAway).Contains(TEXT("NaN")));
			TestTrue(TEXT("Scale before liveness"), MoveRaise(Removed, ZeroScale).Contains(TEXT("Scale must be non-zero")));
			TestTrue(TEXT("Liveness last"), MoveRaise(Removed, FTransform(FVector(300.0, 0.0, 0.0))).Contains(TEXT("is not a live instance of")));
			TestTrue(TEXT("Live instance accepted"), MoveRaise(Instance.Handle, FTransform(FVector(300.0, 0.0, 0.0))).IsEmpty());
		});

		It(TEXT("raises for a game-world manager"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world fixture"), Game.IsReady()))
			{
				return;
			}
			SetLockInstanceLocation(*Game.Manager, false);
			bool bMoved = true;
			const FString Raise = CaptureRaise([&bMoved, &Game]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Game.Handle, FTransform(FVector(300.0, 0.0, 0.0))
					, /*bWorldSpace*/true);
			});
			TestFalse(TEXT("Returns false"), bMoved);
			TestTrue(TEXT("Raise names the game world"), Raise.Contains(TEXT("game world")));
		});

		It(TEXT("raises for a location outside the manager's World Partition cell"), [this]()
		{
			FPartitionedInstance Instance;
			if (!SetUpPartitionedInstance(Instance))
			{
				return;
			}
			bool bMoved = true;
			const FVector Outside = Instance.CellBounds.Max + FVector(Instance.CellBounds.GetSize().X, 0.0, 0.0);
			FString Raise = CaptureRaise([&bMoved, &Instance, &Outside]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Instance.Handle, FTransform(Outside), /*bWorldSpace*/true);
			});
			TestFalse(TEXT("Outside the cell: returns false"), bMoved);
			TestTrue(TEXT("Outside the cell: raise names the streaming bounds"), Raise.Contains(TEXT("streaming bounds")));

			// the same place given manager-relative
			const FTransform OutsideRelative = FTransform(Outside).GetRelativeTransform(Instance.Manager->GetActorTransform());
			Raise = CaptureRaise([&bMoved, &Instance, &OutsideRelative]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Instance.Handle, OutsideRelative, /*bWorldSpace*/false);
			});
			TestFalse(TEXT("Outside the cell (manager space): returns false"), bMoved);
			TestTrue(TEXT("Outside the cell (manager space): raise names the streaming bounds"), Raise.Contains(TEXT("streaming bounds")));
		});

		It(TEXT("accepts a location inside the manager's World Partition cell"), [this]()
		{
			FPartitionedInstance Instance;
			if (!SetUpPartitionedInstance(Instance))
			{
				return;
			}
			bool bMoved = false;
			const FVector Inside = Instance.CellBounds.GetCenter() + FVector(10.0, 10.0, 0.0);
			const FString Raise = CaptureRaise([&bMoved, &Instance, &Inside]()
			{
				bMoved = UInstancedActorsEditorScriptingLibrary::SetInstanceTransform(Instance.Handle, FTransform(Inside), /*bWorldSpace*/true);
			});
			TestTrue(TEXT("Inside the cell: no raise"), Raise.IsEmpty() && bMoved);
		});
	});

	Describe(TEXT("DuplicateActorInstance"), [this]()
	{
		It(TEXT("adds a copy in the same data object at the same stored transform"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Source = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Source.GetManager();
			UInstancedActorsData* InstanceData = Source.GetInstanceActorData();
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestNotNull(TEXT("Data object"), InstanceData))
			{
				return;
			}
			SetLockInstanceLocation(*Manager, false);
			UInstancedStaticMeshComponent* Preview = FindFirstPreview(*InstanceData);
			if (!TestNotNull(TEXT("Preview component"), Preview))
			{
				return;
			}
			const int32 PreviewInstancesBefore = Preview->GetInstanceCount();

			FInstancedActorsInstanceHandle Duplicate;
			Raise = CaptureRaise([&Duplicate, &Source]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Source);
			});
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			if (!TestTrue(TEXT("Duplicate live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Duplicate)))
			{
				return;
			}
			TestEqual(TEXT("Same data object"), Duplicate.GetInstanceActorData(), InstanceData);
			TestTrue(TEXT("Distinct slot"), Duplicate.GetIndex() != Source.GetIndex());
			TestTrue(TEXT("Same stored transform")
				, InstanceData->InstanceTransforms[Duplicate.GetIndex()].Equals(InstanceData->InstanceTransforms[Source.GetIndex()]));
			TestEqual(TEXT("Two live instances"), Manager->GetNumValidInstances(), 2);
			TestEqual(TEXT("One more preview instance"), Preview->GetInstanceCount(), PreviewInstancesBefore + 1);
		});

		It(TEXT("lands the copy in the source's tagged data object, not the untagged one of the same class"), [this]()
		{
			// registered for the process; re-registering the same name on a later run is a no-op
			const FGameplayTag Marker = UGameplayTagsManager::Get().AddNativeGameplayTag(TEXT("InstancedActors.ScriptingTest.Marker"));
			FGameplayTagContainer Tags;
			Tags.AddTag(Marker);
			FInstancedActorsInstanceHandle Source;
			FString Raise = CaptureRaise([this, &Source, &Tags]()
			{
				Source = UInstancedActorsEditorScriptingLibrary::InstanceActor(AInstancedActorsScriptingTestMeshActor::StaticClass()
					, FTransform(FVector(100.0, 0.0, 0.0)), Level(), Tags, AInstancedActorsManager::StaticClass());
			});
			if (!TestTrue(TEXT("Tagged add"), Raise.IsEmpty() && UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Source)))
			{
				return;
			}
			const FInstancedActorsInstanceHandle Untagged = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FVector(100.0, 0.0, 0.0), Raise);
			UInstancedActorsData* TaggedData = Source.GetInstanceActorData();
			UInstancedActorsData* UntaggedData = Untagged.GetInstanceActorData();
			if (!TestNotNull(TEXT("Tagged data object"), TaggedData) || !TestNotNull(TEXT("Untagged data object"), UntaggedData))
			{
				return;
			}
			TestEqual(TEXT("One manager for the cell"), Untagged.GetManager(), Source.GetManager());
			TestTrue(TEXT("Two data objects for the class"), TaggedData != UntaggedData);
			TestTrue(TEXT("Tagged data object carries the marker"), TaggedData->GetAdditionalTags().GetTags().HasTagExact(Marker));
			SetLockInstanceLocation(*Source.GetManager(), false);

			FInstancedActorsInstanceHandle Duplicate;
			Raise = CaptureRaise([&Duplicate, &Source]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Source);
			});
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestEqual(TEXT("Copy in the tagged data object"), Duplicate.GetInstanceActorData(), TaggedData);
			TestEqual(TEXT("Tagged data object grew"), TaggedData->GetNumInstances(), 2);
			TestEqual(TEXT("Untagged data object untouched"), UntaggedData->GetNumInstances(), 1);
		});

		It(TEXT("keeps the copy at the source's world transform on a manager with a non-identity transform"), [this]()
		{
			const FTransform ManagerTransform(FRotator(0.0, 90.0, 0.0), FVector(1000.0, 500.0, 0.0));
			AInstancedActorsManager* Manager = Editor->World().SpawnActor<AInstancedActorsManager>(AInstancedActorsManager::StaticClass()
				, ManagerTransform);
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			UInstancedActorsData& InstanceData = Manager->GetOrCreateActorInstanceData(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FInstancedActorsTagSet());
			const FTransform SourceWorld(FRotator(0.0, 45.0, 0.0), FVector(1100.0, 600.0, 50.0));
			const FInstancedActorsInstanceHandle Source = InstanceData.AddInstance(SourceWorld, /*bWorldSpace*/true);
			SetLockInstanceLocation(*Manager, false);

			FInstancedActorsInstanceHandle Duplicate;
			const FString Raise = CaptureRaise([&Duplicate, &Source]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Source);
			});
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			if (!TestTrue(TEXT("Duplicate live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Duplicate)))
			{
				return;
			}
			const FTransform DuplicateWorld = InstanceData.InstanceTransforms[Duplicate.GetIndex()] * Manager->GetActorTransform();
			TestTrue(TEXT("World transform of the copy equals the source's"), DuplicateWorld.Equals(SourceWorld, 0.01));
		});

		It(TEXT("raises for a default handle"), [this]()
		{
			FInstancedActorsInstanceHandle Duplicate;
			const FString Raise = CaptureRaise([&Duplicate]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(FInstancedActorsInstanceHandle());
			});
			TestTrue(TEXT("Raise names the handle"), Raise.Contains(TEXT("does not name a live instance")));
			TestFalse(TEXT("No handle"), Duplicate.IsValid());
		});

		It(TEXT("raises for a locked manager, the default"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Locked = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Locked.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			FInstancedActorsInstanceHandle Duplicate;
			Raise = CaptureRaise([&Duplicate, &Locked]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Locked);
			});
			TestTrue(TEXT("Raise names the lock"), Raise.Contains(TEXT("lock_instance_location")));
			TestFalse(TEXT("No handle"), Duplicate.IsValid());
			TestEqual(TEXT("Nothing added"), Manager->GetNumValidInstances(), 1);
		});

		It(TEXT("raises for a removed slot"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Removed = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(200.0, 0.0, 0.0)
				, Raise);
			if (!TestNotNull(TEXT("Manager"), Removed.GetManager()))
			{
				return;
			}
			SetLockInstanceLocation(*Removed.GetManager(), false);
			TestTrue(TEXT("Removed"), ScriptedRemove(Removed, Raise, /*bDestroyManagerIfEmpty*/false));
			FInstancedActorsInstanceHandle Duplicate;
			Raise = CaptureRaise([&Duplicate, &Removed]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Removed);
			});
			TestTrue(TEXT("Raise names the handle"), Raise.Contains(TEXT("does not name a live instance")));
			TestFalse(TEXT("No handle"), Duplicate.IsValid());
		});

		It(TEXT("raises for a full data object and leaves the undo stack alone"), [this]()
		{
			// the empty actor's data has no preview components to grow
			FString Raise;
			const FInstancedActorsInstanceHandle Full = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(300.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* FullData = Full.GetInstanceActorData();
			if (!TestNotNull(TEXT("Manager"), Full.GetManager()) || !TestNotNull(TEXT("Empty-actor data"), FullData))
			{
				return;
			}
			SetLockInstanceLocation(*Full.GetManager(), false);
			FillDataObject(*FullData);
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();
			FInstancedActorsInstanceHandle Duplicate;
			Raise = CaptureRaise([&Duplicate, &Full]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Full);
			});
			TestTrue(TEXT("Raise names the limit"), Raise.Contains(TEXT("use a smaller IA grid")));
			TestFalse(TEXT("No handle"), Duplicate.IsValid());
			TestEqual(TEXT("Refusal leaves the undo stack alone"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore);
		});

		It(TEXT("keeps a caller's open transaction and its record when it refuses a full data object"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Full = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(300.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Full.GetManager();
			UInstancedActorsData* FullData = Full.GetInstanceActorData();
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestNotNull(TEXT("Empty-actor data"), FullData))
			{
				return;
			}
			SetLockInstanceLocation(*Manager, false);
			FillDataObject(*FullData);
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();
			const FVector ManagerLocation = Manager->GetActorLocation();
			FInstancedActorsInstanceHandle Duplicate;
			bool bTransactionStillOpen = false;
			{
				FScopedTransaction Outer(NSLOCTEXT("InstancedActorsScriptingTest", "OuterDuplicateTransaction", "Outer"));
				Manager->Modify();
				Manager->SetActorLocation(ManagerLocation + FVector(0.0, 0.0, 10.0));
				Raise = CaptureRaise([&Duplicate, &Full]()
				{
					Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Full);
				});
				bTransactionStillOpen = GEditor->IsTransactionActive();
			}
			TestTrue(TEXT("Raise names the limit"), Raise.Contains(TEXT("use a smaller IA grid")));
			TestTrue(TEXT("The caller's transaction stayed open"), bTransactionStillOpen);
			TestEqual(TEXT("The caller's record was kept"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore + 1);
			TestTrue(TEXT("Undo restores the caller's edit"), GEditor->UndoTransaction());
			TestTrue(TEXT("Manager back"), Manager->GetActorLocation().Equals(ManagerLocation));
		});

		It(TEXT("raises for a handle whose manager is destroyed"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			TestTrue(TEXT("Manager destroyed"), Editor->World().DestroyActor(Manager));
			FInstancedActorsInstanceHandle Duplicate;
			Raise = CaptureRaise([&Duplicate, &Handle]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Handle);
			});
			TestTrue(TEXT("Raise names the manager"), Raise.Contains(TEXT("manager is gone")));
			TestFalse(TEXT("No handle"), Duplicate.IsValid());
		});

		It(TEXT("raises for a game-world manager"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world fixture"), Game.IsReady()))
			{
				return;
			}
			SetLockInstanceLocation(*Game.Manager, false);
			FInstancedActorsInstanceHandle Duplicate;
			const FString Raise = CaptureRaise([&Duplicate, &Game]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Game.Handle);
			});
			TestTrue(TEXT("Raise names the game world"), Raise.Contains(TEXT("game world")));
			TestFalse(TEXT("No handle"), Duplicate.IsValid());
		});

		It(TEXT("raises for a begun-play manager in an editor world"), [this]()
		{
			AInstancedActorsManager* Manager = Editor->World().SpawnActor<AInstancedActorsScriptingTestBegunPlayManager>(FVector::ZeroVector
				, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			UInstancedActorsData& InstanceData = Manager->GetOrCreateActorInstanceData(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FInstancedActorsTagSet(), /*bCreateEditorPreviewISMCs*/false);
			const FInstancedActorsInstanceHandle Source = InstanceData.AddInstance(FTransform(FVector(100.0, 0.0, 0.0)), /*bWorldSpace*/true);
			SetLockInstanceLocation(*Manager, false);
			Manager->DispatchBeginPlay();
			if (!TestTrue(TEXT("Manager has begun play"), Manager->HasActorBegunPlay()))
			{
				return;
			}

			FInstancedActorsInstanceHandle Duplicate;
			FString Raise = CaptureRaise([&Duplicate, &Source]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Source);
			});
			TestTrue(TEXT("Duplicate raise names begun play"), Raise.Contains(TEXT("begun play")));
			TestFalse(TEXT("No handle"), Duplicate.IsValid());

			bool bRemoved = false;
			Raise = CaptureRaise([&bRemoved, &Source]()
			{
				bRemoved = UInstancedActorsEditorScriptingLibrary::RemoveActorInstance(Source, /*bDestroyManagerIfEmpty*/false);
			});
			TestFalse(TEXT("Remove refused"), bRemoved);
			TestTrue(TEXT("Remove raise names begun play"), Raise.Contains(TEXT("begun play")));
			TestEqual(TEXT("Nothing changed"), Manager->GetNumValidInstances(), 1);
		});

		It(TEXT("works in an editor world without the Instanced Actors subsystem"), [this]()
		{
			FScopedPreviewWorld Preview(TEXT("InstancedActorsScriptingPreviewWorld"));
			UWorld* PreviewWorld = Preview.Get();
			if (!TestNotNull(TEXT("Preview world"), PreviewWorld))
			{
				return;
			}
			TestNull(TEXT("No subsystem in the preview world"), PreviewWorld->GetSubsystem<UInstancedActorsSubsystem>());
			AInstancedActorsManager* Manager = PreviewWorld->SpawnActor<AInstancedActorsManager>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			UInstancedActorsData& InstanceData = Manager->GetOrCreateActorInstanceData(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FInstancedActorsTagSet()
				, /*bCreateEditorPreviewISMCs*/false);
			const FInstancedActorsInstanceHandle Source = InstanceData.AddInstance(FTransform(FVector(100.0, 0.0, 0.0)), /*bWorldSpace*/true);
			SetLockInstanceLocation(*Manager, false);

			FInstancedActorsInstanceHandle Duplicate;
			const FString Raise = CaptureRaise([&Duplicate, &Source]()
			{
				Duplicate = UInstancedActorsEditorScriptingLibrary::DuplicateActorInstance(Source);
			});
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestTrue(TEXT("Duplicate live"), UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Duplicate));
			TestEqual(TEXT("Two live instances"), Manager->GetNumValidInstances(), 2);
		});
	});

	Describe(TEXT("ConvertActorsToInstancedActors"), [this]()
	{
		It(TEXT("replaces an actor with an instance at its transform"), [this]()
		{
			const FTransform ActorTransform(FRotator(0.0, 30.0, 0.0), FVector(100.0, 50.0, 0.0), FVector(2.0, 2.0, 2.0));
			AActor* Actor = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(ActorTransform.GetLocation()
				, ActorTransform.Rotator());
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			Actor->SetActorScale3D(ActorTransform.GetScale3D());

			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			if (!TestEqual(TEXT("One manager"), Managers.Num(), 1) || !TestTrue(TEXT("Manager live"), IsValid(Managers[0])))
			{
				return;
			}
			AInstancedActorsManager* Manager = Managers[0];
			TestFalse(TEXT("Actor destroyed"), IsValid(Actor));
			TestEqual(TEXT("One instance"), Manager->GetNumValidInstances(), 1);
			const TArray<FTransform> Transforms = CollectInstanceTransforms(*Manager);
			if (TestEqual(TEXT("One instance transform"), Transforms.Num(), 1))
			{
				TestTrue(TEXT("Instance at the actor's transform"), Transforms[0].Equals(ActorTransform, 0.01));
			}
		});

		It(TEXT("converts several actors of one cell into one manager, also inside a caller's transaction"), [this]()
		{
			AActor* First = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(100.0, 0.0, 0.0), FRotator::ZeroRotator);
			AActor* Second = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(200.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("First"), First) || !TestNotNull(TEXT("Second"), Second))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			FString Raise;
			bool bTransactionStillOpen = false;
			{
				FScopedTransaction Outer(NSLOCTEXT("InstancedActorsScriptingTest", "OuterConvertTransaction", "Outer"));
				Raise = ScriptedConvertToInstancedActors({ First, Second }, Level(), Managers);
				bTransactionStillOpen = GEditor->IsTransactionActive();
			}
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestTrue(TEXT("The caller's transaction was still open"), bTransactionStillOpen);
			if (!TestEqual(TEXT("One manager for both"), Managers.Num(), 1) || !TestTrue(TEXT("Manager live"), IsValid(Managers[0])))
			{
				return;
			}
			TestEqual(TEXT("Two instances"), Managers[0]->GetNumValidInstances(), 2);
			TestFalse(TEXT("First destroyed"), IsValid(First));
			TestFalse(TEXT("Second destroyed"), IsValid(Second));
		});

		It(TEXT("deselects a converted actor so no stale selection remains"), [this]()
		{
			AActor* Actor = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(100.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
			GEditor->SelectActor(Actor, /*bInSelected*/true, /*bNotify*/false);
			if (!TestTrue(TEXT("Selected before"), Actor->IsSelected()))
			{
				return;
			}
			int32 NumSelectionChanges = 0;
			const FDelegateHandle Listener = USelection::SelectionChangedEvent.AddLambda([&NumSelectionChanges](UObject*) { ++NumSelectionChanges; });
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			USelection::SelectionChangedEvent.Remove(Listener);
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestFalse(TEXT("Actor deselected"), Actor->IsSelected());
			TestFalse(TEXT("Not in the selection set"), GEditor->GetSelectedActors()->IsSelected(Actor));
			TestEqual(TEXT("Script conversion selects nothing"), GEditor->GetSelectedActorCount(), 0);
			TestEqual(TEXT("Listeners told once"), NumSelectionChanges, 1);
		});

		It(TEXT("raises for a manager in the input"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			AInstancedActorsManager* Manager = Editor->World().SpawnActor<AInstancedActorsManager>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Actor"), Actor) || !TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor, Manager }, nullptr, Managers);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Actors[1] is an InstancedActorsManager")));
			TestTrue(TEXT("Raise points at the other function"), Raise.Contains(TEXT("convert_instanced_actors_to_actors")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestTrue(TEXT("No result"), Managers.IsEmpty());
			TestEqual(TEXT("Input manager untouched"), Manager->GetNumValidInstances(), 0);
		});

		It(TEXT("raises for a None entry"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor, nullptr }, nullptr, Managers);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Actors[1] is None")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a repeated entry"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor, Actor }, nullptr, Managers);
			TestTrue(TEXT("Raise names both entries"), Raise.Contains(TEXT("Actors[1] repeats Actors[0]")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("names an entry past 999 without digit grouping"), [this]()
		{
			TArray<AActor*> Actors;
			Actors.Reserve(1001);
			for (int32 Index = 0; Index < 1000; ++Index)
			{
				AActor* Actor = Editor->World().SpawnActor<AActor>();
				if (!TestNotNull(TEXT("Actor"), Actor))
				{
					return;
				}
				Actors.Add(Actor);
			}
			Actors.Add(nullptr);
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors(Actors, nullptr, Managers);
			TestTrue(TEXT("Raise names the entry as Actors[1000]"), Raise.Contains(TEXT("Actors[1000] is None")));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for the world settings in the input"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor, Editor->World().GetWorldSettings() }, nullptr, Managers);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Actors[1] is the world settings")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for the level script actor in the input"), [this]()
		{
			// a world made by CreateWorld has no level blueprint, so the actor is spawned here
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			ALevelScriptActor* LevelScript = Level()->GetLevelScriptActor();
			if (LevelScript == nullptr)
			{
				LevelScript = Editor->World().SpawnActor<ALevelScriptActor>();
			}
			if (!TestNotNull(TEXT("Actor"), Actor) || !TestNotNull(TEXT("Level script actor"), LevelScript))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor, LevelScript }, nullptr, Managers);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Actors[1] is the level script actor")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor) && IsValid(LevelScript));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for an entry in no world"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			AActor* Homeless = NewObject<AInstancedActorsScriptingTestMeshActor>(GetTransientPackage());
			if (!TestNotNull(TEXT("Actor"), Actor) || !TestNotNull(TEXT("Homeless actor"), Homeless))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor, Homeless }, nullptr, Managers);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Actors[1] is in no world")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a world without a current level when Level is None"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			ULevel* CurrentLevel = Editor->World().GetCurrentLevel();
			Editor->World().SetCurrentLevel(nullptr);
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			Editor->World().SetCurrentLevel(CurrentLevel);
			TestTrue(TEXT("Raise names the level"), Raise.Contains(TEXT("has no current level")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a destroyed entry"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			AActor* Destroyed = SpawnMeshActor(FVector(200.0, 0.0, 0.0));
			if (!TestNotNull(TEXT("Actor"), Actor) || !TestNotNull(TEXT("Second actor"), Destroyed))
			{
				return;
			}
			TestTrue(TEXT("Destroyed"), Destroyed->Destroy());
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor, Destroyed }, nullptr, Managers);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Actors[1] is being destroyed")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for actors from two worlds"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			FEditorWorldFixture Other;
			AActor* OtherActor = Other.World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Actor"), Actor) || !TestNotNull(TEXT("Other-world actor"), OtherActor))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor, OtherActor }, nullptr, Managers);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Actors[1] is in another world")));
			TestTrue(TEXT("Both actors still there"), IsValid(Actor) && IsValid(OtherActor));
			TestEqual(TEXT("No manager spawned here"), CountManagers(Editor->World()), 0);
			TestEqual(TEXT("Other world untouched"), CountManagers(Other.World()), 0);
		});

		It(TEXT("raises for a Level of another world"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			FEditorWorldFixture Other;
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor }, Other.Level(), Managers);
			TestTrue(TEXT("Raise names the level"), Raise.Contains(TEXT("Level is in another world")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("Other world untouched"), CountManagers(Other.World()), 0);
		});

		It(TEXT("raises for a class without settings at enforcement level 2"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			SettingsPresence->Set(TEXT("2"));
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			TestTrue(TEXT("Raise names the actor"), Raise.Contains(TEXT("Actors[0]")));
			TestTrue(TEXT("Raise names the registry"), Raise.Contains(TEXT("ActorClassSettingsRegistry")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a zero-scale actor"), [this]()
		{
			AActor* Actor = SpawnMeshActor(FVector(100.0, 0.0, 0.0));
			AActor* Flat = SpawnMeshActor(FVector(300.0, 0.0, 0.0));
			if (!TestNotNull(TEXT("Actor"), Actor) || !TestNotNull(TEXT("Flat actor"), Flat))
			{
				return;
			}
			Flat->SetActorScale3D(FVector::ZeroVector);
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor, Flat }, nullptr, Managers);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Actors[1]")) && Raise.Contains(TEXT("Scale must be non-zero")));
			TestTrue(TEXT("Both actors still there"), IsValid(Actor) && IsValid(Flat));
			TestTrue(TEXT("No result"), Managers.IsEmpty());
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a locked level"), [this]()
		{
			AActor* Actor = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(100.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			Level()->bLocked = true;
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			Level()->bLocked = false;
			TestTrue(TEXT("Raise names the lock"), Raise.Contains(TEXT("is locked")));
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), 0);
		});

		It(TEXT("raises for a game world"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world fixture"), Game.IsReady()))
			{
				return;
			}
			AActor* GameActor = Game.Wrapper.GetTestWorld()->SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector::ZeroVector
				, FRotator::ZeroRotator);
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ GameActor }, nullptr, Managers);
			TestTrue(TEXT("Game world: raise"), Raise.Contains(TEXT("game world")));
			TestTrue(TEXT("Game world: actor untouched"), IsValid(GameActor));
			TestTrue(TEXT("No result"), Managers.IsEmpty());
		});

		It(TEXT("raises for an editor world without the subsystem"), [this]()
		{
			FScopedPreviewWorld Preview(TEXT("InstancedActorsScriptingConvertPreviewWorld"));
			UWorld* PreviewWorld = Preview.Get();
			if (!TestNotNull(TEXT("Preview world"), PreviewWorld))
			{
				return;
			}
			AActor* PreviewActor = PreviewWorld->SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator);
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ PreviewActor }, nullptr, Managers);
			TestTrue(TEXT("No subsystem: raise"), Raise.Contains(TEXT("has no Instanced Actors subsystem")));
			TestTrue(TEXT("No subsystem: actor untouched"), IsValid(PreviewActor));
			TestTrue(TEXT("No result"), Managers.IsEmpty());
		});

		// the rollback of a batch whose add fails in the plugin has no spec: after the pre-checks that add fails only for a cell manager on
		// disk but not loaded, so a saved, partially loaded World Partition map, which the fixtures do not build
		It(TEXT("refuses the actor whose add would overflow a data object counting the batch's own adds, before any add"), [this]()
		{
			// a partitioned world, so a far actor gets a manager of its own; the data object has one slot left for two actors of the class
			FTestConsoleVariable Recycling(TEXT("IA.RecycleInvalidInstances"));
			Recycling.Set(TEXT("0"));
			Editor.Reset();
			Editor = MakeUnique<FEditorWorldFixture>(nullptr, NAME_None, UWorld::InitializationValues().CreateWorldPartition(true));
			if (!TestTrue(TEXT("Partitioned world"), Editor->World().IsPartitionedWorld()))
			{
				return;
			}
			FString Raise;
			const FInstancedActorsInstanceHandle Seed = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(300.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* Data = Seed.GetInstanceActorData();
			AInstancedActorsManager* Manager = Seed.GetManager();
			if (!TestNotNull(TEXT("Data object"), Data) || !TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			FillDataObject(*Data, FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX - 1);
			const int32 ValidInstancesBefore = Manager->GetNumValidInstances();
			const int32 SlotsBefore = Data->GetNumInstances();
			const int32 ManagersBefore = CountManagers(Editor->World());
			AActor* First = Editor->World().SpawnActor<AInstancedActorsScriptingTestEmptyActor>(FVector(300.0, 0.0, 0.0), FRotator::ZeroRotator);
			AActor* Second = Editor->World().SpawnActor<AInstancedActorsScriptingTestEmptyActor>(FVector(310.0, 0.0, 0.0), FRotator::ZeroRotator);
			// a third actor two cells over: its own cell has room, and the refusal stops the batch before its manager is spawned
			const FVector FarLocation(2.0 * Manager->GetGridSize() + 300.0, 0.0, 0.0);
			AActor* Far = Editor->World().SpawnActor<AInstancedActorsScriptingTestEmptyActor>(FarLocation, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("First"), First) || !TestNotNull(TEXT("Second"), Second) || !TestNotNull(TEXT("Far"), Far))
			{
				return;
			}
			if (!TestNotNull(TEXT("Transactor"), GEditor->Trans.Get()))
			{
				return;
			}
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();

			TArray<AInstancedActorsManager*> Managers;
			Raise = ScriptedConvertToInstancedActors({ Far, First, Second }, nullptr, Managers);
			TestTrue(TEXT("Raise names the overflowing actor"), Raise.Contains(TEXT("Actors[2]")));
			TestTrue(TEXT("Raise names the batch and the limit")
				, Raise.Contains(TEXT("the batch fills")) && Raise.Contains(TEXT("use a smaller IA grid")));
			TestTrue(TEXT("Raise names the manager"), Raise.Contains(Manager->GetPathName()));
			TestTrue(TEXT("No result"), Managers.IsEmpty());
			TestTrue(TEXT("Actors still there"), IsValid(First) && IsValid(Second) && IsValid(Far));
			TestEqual(TEXT("Instance count unchanged"), Manager->GetNumValidInstances(), ValidInstancesBefore);
			TestEqual(TEXT("Slot count unchanged"), Data->GetNumInstances(), SlotsBefore);
			TestEqual(TEXT("No manager spawned"), CountManagers(Editor->World()), ManagersBefore);
			TestEqual(TEXT("Refusal leaves the undo stack alone"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore);

			// with recycling on a removed slot counts as room: the free index and the removed slot take First and Second, Third overflows
			if (!TestTrue(TEXT("Seed removed"), Manager->RemoveActorInstance(Seed)))
			{
				return;
			}
			Recycling.Set(TEXT("1"));
			AActor* Third = Editor->World().SpawnActor<AInstancedActorsScriptingTestEmptyActor>(FVector(320.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Third"), Third))
			{
				return;
			}
			const int32 RecycledSlotsBefore = Data->GetNumInstances();
			bool bNestedTransactionStillOpen = false;
			{
				FScopedTransaction Outer(NSLOCTEXT("InstancedActorsScriptingTest", "OuterTransaction", "Outer"));
				Raise = ScriptedConvertToInstancedActors({ Far, First, Second, Third }, nullptr, Managers);
				bNestedTransactionStillOpen = GEditor->IsTransactionActive();
			}
			TestTrue(TEXT("Recycling: raise names the overflowing actor")
				, Raise.Contains(TEXT("Actors[3]")) && Raise.Contains(TEXT("the batch fills")));
			TestTrue(TEXT("Recycling: actors still there"), IsValid(First) && IsValid(Second) && IsValid(Far) && IsValid(Third));
			TestEqual(TEXT("Recycling: slot count unchanged"), Data->GetNumInstances(), RecycledSlotsBefore);
			TestEqual(TEXT("Recycling: no manager spawned"), CountManagers(Editor->World()), ManagersBefore);
			TestTrue(TEXT("Recycling: the caller's transaction was still open"), bNestedTransactionStillOpen);

			// the batch that fits converts: First and Second fill the data object, Far gets its manager
			Raise = ScriptedConvertToInstancedActors({ Far, First, Second }, nullptr, Managers);
			TestTrue(TEXT("Fitting batch: no raise"), Raise.IsEmpty());
			TestEqual(TEXT("Fitting batch: two managers"), Managers.Num(), 2);
			TestTrue(TEXT("Fitting batch: the seed's manager is one of the two"), Managers.Contains(Manager));
			AInstancedActorsManager* const* FarManager = Managers.FindByPredicate([Manager](const AInstancedActorsManager* Candidate)
			{
				return Candidate != Manager;
			});
			TestTrue(TEXT("Fitting batch: the other manager holds Far's instance alone")
				, FarManager != nullptr && (*FarManager)->GetNumValidInstances() == 1);
			TestTrue(TEXT("Fitting batch: actors destroyed"), !IsValid(First) && !IsValid(Second) && !IsValid(Far));
			TestEqual(TEXT("Fitting batch: data object full"), Data->GetNumInstances()
				, static_cast<int32>(FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX));
			TestEqual(TEXT("Fitting batch: no free slot left"), Data->GetNumFreeInstances(), 0);
		});

		It(TEXT("counts the batch per manager outside World Partition, where every cell maps to the level's one manager"), [this]()
		{
			// one slot left; the two actors are in different cells of the default grid (a manager spawned outside World Partition keeps
			// APartitionActor's grid size of 1, so the default is read from the class), which the non-partitioned lookup does not tell apart
			FTestConsoleVariable Recycling(TEXT("IA.RecycleInvalidInstances"));
			Recycling.Set(TEXT("0"));
			FString Raise;
			const FInstancedActorsInstanceHandle Seed = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(300.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* Data = Seed.GetInstanceActorData();
			AInstancedActorsManager* Manager = Seed.GetManager();
			if (!TestNotNull(TEXT("Data object"), Data) || !TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			FillDataObject(*Data, FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX - 1);
			const int32 SlotsBefore = Data->GetNumInstances();
			const int32 ValidInstancesBefore = Manager->GetNumValidInstances();
			const uint32 DefaultGridSize = Manager->GetDefaultGridSize(&Editor->World());
			const FVector NearLocation(310.0, 0.0, 0.0);
			const FVector FarLocation(2.0 * DefaultGridSize + 300.0, 0.0, 0.0);
			if (!TestFalse(TEXT("The two actors are in different cells of the default grid")
				, UActorPartitionSubsystem::FCellCoord::GetCellCoord(NearLocation, Level(), DefaultGridSize)
					== UActorPartitionSubsystem::FCellCoord::GetCellCoord(FarLocation, Level(), DefaultGridSize)))
			{
				return;
			}
			AActor* Near = Editor->World().SpawnActor<AInstancedActorsScriptingTestEmptyActor>(NearLocation, FRotator::ZeroRotator);
			AActor* Far = Editor->World().SpawnActor<AInstancedActorsScriptingTestEmptyActor>(FarLocation, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Near"), Near) || !TestNotNull(TEXT("Far"), Far))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			Raise = ScriptedConvertToInstancedActors({ Near, Far }, nullptr, Managers);
			TestTrue(TEXT("Raise names the second actor and the batch")
				, Raise.Contains(TEXT("Actors[1]")) && Raise.Contains(TEXT("the batch fills")));
			TestFalse(TEXT("Raise does not mention removed slots"), Raise.Contains(TEXT("removed")));
			TestTrue(TEXT("No result"), Managers.IsEmpty());
			TestTrue(TEXT("Actors still there"), IsValid(Near) && IsValid(Far));
			TestEqual(TEXT("Slot count unchanged"), Data->GetNumInstances(), SlotsBefore);
			TestEqual(TEXT("Instance count unchanged"), Manager->GetNumValidInstances(), ValidInstancesBefore);
			TestEqual(TEXT("Still one manager"), CountManagers(Editor->World()), 1);

			// with a removed slot and recycling off the overflow text names the slot and the switch
			if (!TestTrue(TEXT("Seed removed"), Manager->RemoveActorInstance(Seed)))
			{
				return;
			}
			Raise = ScriptedConvertToInstancedActors({ Near, Far }, nullptr, Managers);
			TestTrue(TEXT("Removed slot: raise names the second actor and the batch")
				, Raise.Contains(TEXT("Actors[1]")) && Raise.Contains(TEXT("the batch fills")));
			TestTrue(TEXT("Removed slot: raise names the slot and the switch")
				, Raise.Contains(TEXT("1 of its slots removed")) && Raise.Contains(TEXT("IA.RecycleInvalidInstances")));
			TestEqual(TEXT("Removed slot: slot count unchanged"), Data->GetNumInstances(), SlotsBefore);
		});

		It(TEXT("raises for an actor whose data object in the cell's manager is already full, naming the removed slots when there are some"), [this]()
		{
			FTestConsoleVariable Recycling(TEXT("IA.RecycleInvalidInstances"));
			Recycling.Set(TEXT("0"));
			FString Raise;
			const FInstancedActorsInstanceHandle Seed = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(300.0, 0.0, 0.0)
				, Raise);
			UInstancedActorsData* Data = Seed.GetInstanceActorData();
			AInstancedActorsManager* Manager = Seed.GetManager();
			AActor* Actor = Editor->World().SpawnActor<AInstancedActorsScriptingTestEmptyActor>(FVector(310.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Data object"), Data) || !TestNotNull(TEXT("Manager"), Manager) || !TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			FillDataObject(*Data);
			TArray<AInstancedActorsManager*> Managers;
			Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			TestTrue(TEXT("Full: raise names the actor"), Raise.Contains(TEXT("Actors[0]")));
			TestTrue(TEXT("Full: raise is the full data object's, not the batch's")
				, Raise.Contains(TEXT(" holds ")) && Raise.Contains(TEXT("use a smaller IA grid")) && !Raise.Contains(TEXT("the batch fills")));
			TestFalse(TEXT("Full: raise does not mention removed slots"), Raise.Contains(TEXT("removed")));
			TestTrue(TEXT("Full: no result"), Managers.IsEmpty());
			TestTrue(TEXT("Full: actor still there"), IsValid(Actor));

			if (!TestTrue(TEXT("Seed removed"), Manager->RemoveActorInstance(Seed)))
			{
				return;
			}
			Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			TestTrue(TEXT("Removed slot: raise names the actor, the slots and the switch"), Raise.Contains(TEXT("Actors[0]"))
				&& Raise.Contains(TEXT("removed slots")) && Raise.Contains(TEXT("IA.RecycleInvalidInstances")));
			TestTrue(TEXT("Removed slot: no result"), Managers.IsEmpty());
		});

		It(TEXT("raises for a Level without a World Partition of its own in a World Partition world"), [this]()
		{
			Editor.Reset();
			Editor = MakeUnique<FEditorWorldFixture>(nullptr, NAME_None, UWorld::InitializationValues().CreateWorldPartition(true));
			if (!TestTrue(TEXT("Partitioned world"), Editor->World().IsPartitionedWorld()))
			{
				return;
			}
			FEditorWorldFixture Plain;
			ULevel* BorrowedLevel = Plain.Level();
			// spawned while the level still reports its own world; the swap below makes the actor and the level report the partitioned one
			AActor* Actor = Plain.World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(100.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Actor"), Actor) || !TestNull(TEXT("BorrowedLevel has no world partition"), BorrowedLevel->GetWorldPartition()))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			FString Raise;
			{
				UWorld* const OwnerBefore = BorrowedLevel->OwningWorld;
				BorrowedLevel->OwningWorld = &Editor->World();
				ON_SCOPE_EXIT
				{
					BorrowedLevel->OwningWorld = OwnerBefore;
				};
				Raise = ScriptedConvertToInstancedActors({ Actor }, BorrowedLevel, Managers);
			}
			TestTrue(TEXT("Raise names the level and World Partition")
				, Raise.Contains(BorrowedLevel->GetPathName()) && Raise.Contains(TEXT("World Partition")));
			TestTrue(TEXT("No result"), Managers.IsEmpty());
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestEqual(TEXT("No manager in the level's own world"), CountManagers(Plain.World()), 0);
		});

		It(TEXT("raises for a begun-play manager in an actor's cell"), [this]()
		{
			AInstancedActorsManager* Manager = Editor->World().SpawnActor<AInstancedActorsScriptingTestBegunPlayManager>(FVector::ZeroVector
				, FRotator::ZeroRotator);
			AActor* Actor = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(100.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			Manager->DispatchBeginPlay();
			if (!TestTrue(TEXT("Manager has begun play"), Manager->HasActorBegunPlay()))
			{
				return;
			}
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			TestTrue(TEXT("Raise names begun play and the actor"), Raise.Contains(TEXT("begun play")) && Raise.Contains(TEXT("Actors[0]")));
			TestTrue(TEXT("No result"), Managers.IsEmpty());
			TestTrue(TEXT("Actor still there"), IsValid(Actor));
			TestTrue(TEXT("No data object added"), Manager->GetAllInstanceData().IsEmpty());
		});

		It(TEXT("returns an empty array for empty input"), [this]()
		{
			TArray<AInstancedActorsManager*> Managers;
			const FString Raise = ScriptedConvertToInstancedActors({}, nullptr, Managers);
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestTrue(TEXT("Empty result"), Managers.IsEmpty());
		});
	});

	Describe(TEXT("ConvertInstancedActorsToActors"), [this]()
	{
		It(TEXT("spawns an actor per instance of a default-locked manager and destroys the manager"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle First = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0
				, 0.0, 0.0)
				, Raise);
			const FInstancedActorsInstanceHandle Second = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(200.0
				, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = First.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestEqual(TEXT("One manager for both"), Second.GetManager(), Manager))
			{
				return;
			}
			TArray<AActor*> Actors;
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
			Raise = ScriptedConvertToActors({ Manager }, Level(), Actors);
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			if (!TestEqual(TEXT("Two actors"), Actors.Num(), 2))
			{
				return;
			}
			TArray<FVector> Locations;
			for (AActor* Actor : Actors)
			{
				TestTrue(TEXT("Actor live"), IsValid(Actor));
				TestTrue(TEXT("Actor class"), Actor && Actor->IsA<AInstancedActorsScriptingTestMeshActor>());
				TestEqual(TEXT("Actor level"), Actor ? Actor->GetLevel() : nullptr, Level());
				Locations.Add(Actor ? Actor->GetActorLocation() : FVector::ZeroVector);
			}
			TestTrue(TEXT("Locations match the instances")
				, Locations.ContainsByPredicate([](const FVector& Location) { return Location.Equals(FVector(100.0, 0.0, 0.0), 0.01); })
				&& Locations.ContainsByPredicate([](const FVector& Location) { return Location.Equals(FVector(200.0, 0.0, 0.0), 0.01); }));
			TestFalse(TEXT("Manager destroyed"), IsValid(Manager));
			TestEqual(TEXT("Script conversion selects nothing"), GEditor->GetSelectedActorCount(), 0);
		});

		It(TEXT("deselects a converted manager so no stale selection remains"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
			GEditor->SelectActor(Manager, /*bInSelected*/true, /*bNotify*/false);
			if (!TestTrue(TEXT("Selected before"), Manager->IsSelected()))
			{
				return;
			}
			int32 NumSelectionChanges = 0;
			const FDelegateHandle Listener = USelection::SelectionChangedEvent.AddLambda([&NumSelectionChanges](UObject*) { ++NumSelectionChanges; });
			TArray<AActor*> Actors;
			Raise = ScriptedConvertToActors({ Manager }, nullptr, Actors);
			USelection::SelectionChangedEvent.Remove(Listener);
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestEqual(TEXT("One actor"), Actors.Num(), 1);
			TestEqual(TEXT("Script conversion selects nothing"), GEditor->GetSelectedActorCount(), 0);
			TestEqual(TEXT("Listeners told once"), NumSelectionChanges, 1);
		});

		It(TEXT("raises for a None entry"), [this]()
		{
			TArray<AActor*> Actors;
			const FString Raise = ScriptedConvertToActors({ nullptr }, nullptr, Actors);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Managers[0] is None")));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("raises for an instance class that is not placeable"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle NotPlaceable = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass()
				, FVector(100.0, 0.0, 0.0), Raise);
			if (!TestNotNull(TEXT("Manager"), NotPlaceable.GetManager()))
			{
				return;
			}
			TArray<AActor*> Actors;
			Raise = ScriptedConvertToActors({ NotPlaceable.GetManager() }, nullptr, Actors);
			TestTrue(TEXT("Raise names the class"), Raise.Contains(TEXT("is not placeable")));
			TestTrue(TEXT("Manager untouched"), IsValid(NotPlaceable.GetManager())
				&& UInstancedActorsEditorScriptingLibrary::IsLiveInstance(NotPlaceable));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("raises for a repeated entry"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			TArray<AActor*> Actors;
			Raise = ScriptedConvertToActors({ Manager, Manager }, nullptr, Actors);
			TestTrue(TEXT("Raise names both entries"), Raise.Contains(TEXT("Managers[1] repeats Managers[0]")));
			TestTrue(TEXT("Manager untouched"), IsValid(Manager) && UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("raises for managers from two worlds"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			FEditorWorldFixture Other;
			AInstancedActorsManager* OtherManager = Other.World().SpawnActor<AInstancedActorsManager>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestNotNull(TEXT("Other-world manager"), OtherManager))
			{
				return;
			}
			TArray<AActor*> Actors;
			Raise = ScriptedConvertToActors({ Manager, OtherManager }, nullptr, Actors);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Managers[1] is in another world")));
			TestTrue(TEXT("Both managers untouched"), IsValid(Manager) && IsValid(OtherManager));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("raises for a Level of another world"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			FEditorWorldFixture Other;
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			TArray<AActor*> Actors;
			Raise = ScriptedConvertToActors({ Manager }, Other.Level(), Actors);
			TestTrue(TEXT("Raise names the level"), Raise.Contains(TEXT("Level is in another world")));
			TestTrue(TEXT("Manager untouched"), IsValid(Manager) && UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("raises for a locked level"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			TArray<AActor*> Actors;
			Level()->bLocked = true;
			Raise = ScriptedConvertToActors({ Manager }, nullptr, Actors);
			Level()->bLocked = false;
			TestTrue(TEXT("Raise names the lock"), Raise.Contains(TEXT("is locked")));
			TestTrue(TEXT("Manager untouched"), IsValid(Manager) && UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("raises for a world without a current level when Level is None"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			TArray<AActor*> Actors;
			Editor->World().SetCurrentLevel(nullptr);
			Raise = ScriptedConvertToActors({ Manager }, nullptr, Actors);
			Editor->World().SetCurrentLevel(Level());
			TestTrue(TEXT("Raise names the level"), Raise.Contains(TEXT("has no current level")));
			TestTrue(TEXT("Manager untouched"), IsValid(Manager) && UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Handle));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("raises for a destroyed entry"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			TestTrue(TEXT("Destroyed"), Manager->Destroy());
			TArray<AActor*> Actors;
			Raise = ScriptedConvertToActors({ Manager }, nullptr, Actors);
			TestTrue(TEXT("Raise names the entry"), Raise.Contains(TEXT("Managers[0] is being destroyed")));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("raises for a game-world manager"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world fixture"), Game.IsReady()))
			{
				return;
			}
			TArray<AActor*> Actors;
			const FString Raise = ScriptedConvertToActors({ Game.Manager }, nullptr, Actors);
			TestTrue(TEXT("Raise names the game world"), Raise.Contains(TEXT("game world")));
			TestTrue(TEXT("Manager untouched"), IsValid(Game.Manager) && Game.Manager->GetNumValidInstances() == 1);
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("raises for a begun-play manager in an editor world"), [this]()
		{
			AInstancedActorsManager* Begun = Editor->World().SpawnActor<AInstancedActorsScriptingTestBegunPlayManager>(FVector::ZeroVector
				, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Begun-play manager"), Begun))
			{
				return;
			}
			Begun->DispatchBeginPlay();
			TArray<AActor*> Actors;
			const FString Raise = ScriptedConvertToActors({ Begun }, nullptr, Actors);
			TestTrue(TEXT("Raise names begun play"), Raise.Contains(TEXT("Managers[0] has begun play")));
			TestTrue(TEXT("Manager untouched"), IsValid(Begun));
			TestTrue(TEXT("No result"), Actors.IsEmpty());
		});

		It(TEXT("keeps the failing test factory out of asset placement"), [this]()
		{
			// the state of the instance UPlacementSubsystem creates for every non-abstract factory class: never armed
			UInstancedActorsScriptingTestFailingActorFactory* Unarmed
				= NewObject<UInstancedActorsScriptingTestFailingActorFactory>(GetTransientPackage());
			UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
			if (!TestNotNull(TEXT("Cube mesh"), Cube))
			{
				return;
			}
			TestFalse(TEXT("An asset of another class is refused"), Unarmed->CanPlaceElementsFromAssetData(FAssetData(Cube)));
		});

		It(TEXT("destroys the actors already spawned when a later spawn fails, leaving the manager in place"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle First = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			const FInstancedActorsInstanceHandle Second = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(200.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = First.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestEqual(TEXT("One manager for both"), Second.GetManager(), Manager))
			{
				return;
			}
			// the factory spawns the first actor and refuses the second; registered first so the editor picks it for the class
			UInstancedActorsScriptingTestFailingActorFactory* Factory
				= NewObject<UInstancedActorsScriptingTestFailingActorFactory>(GetTransientPackage());
			Factory->NewActorClass = AInstancedActorsScriptingTestMeshActor::StaticClass();
			Factory->SetFailAfter(1);
			GEditor->ActorFactories.Insert(Factory, 0);
			ON_SCOPE_EXIT
			{
				GEditor->ActorFactories.Remove(Factory);
			};
			if (!TestNotNull(TEXT("Transactor"), GEditor->Trans.Get()))
			{
				return;
			}
			const int32 UndoEntriesBefore = GEditor->Trans->GetQueueLength();

			TArray<AActor*> Actors;
			Raise = ScriptedConvertToActors({ Manager }, nullptr, Actors);
			TestTrue(TEXT("Raise names the failed spawn"), Raise.Contains(TEXT("Could not spawn an actor")));
			TestEqual(TEXT("Two spawns attempted, the second refused"), Factory->GetNumSpawns(), 2);
			TestTrue(TEXT("No result"), Actors.IsEmpty());
			TestTrue(TEXT("Manager still there"), IsValid(Manager));
			TestEqual(TEXT("Both instances still there"), Manager->GetNumValidInstances(), 2);
			int32 NumMeshActors = 0;
			for (TActorIterator<AInstancedActorsScriptingTestMeshActor> ActorIt(&Editor->World()); ActorIt; ++ActorIt)
			{
				++NumMeshActors;
			}
			TestEqual(TEXT("The spawned actor was destroyed"), NumMeshActors, 0);
			TestEqual(TEXT("Refusal leaves the undo stack alone"), GEditor->Trans->GetQueueLength(), UndoEntriesBefore);
		});

		It(TEXT("returns an empty array for empty input"), [this]()
		{
			TArray<AActor*> Actors;
			const FString Raise = ScriptedConvertToActors({}, nullptr, Actors);
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestTrue(TEXT("Empty result"), Actors.IsEmpty());
		});

		It(TEXT("round-trips an actor through an instance and back within tolerance"), [this]()
		{
			const FTransform ActorTransform(FRotator(10.0, 20.0, 30.0), FVector(150.0, -40.0, 25.0), FVector(1.5, 1.5, 1.5));
			AActor* Actor = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(ActorTransform.GetLocation()
				, ActorTransform.Rotator());
			if (!TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			Actor->SetActorScale3D(ActorTransform.GetScale3D());
			TArray<AInstancedActorsManager*> Managers;
			FString Raise = ScriptedConvertToInstancedActors({ Actor }, nullptr, Managers);
			if (!TestTrue(TEXT("To instances"), Raise.IsEmpty() && Managers.Num() == 1))
			{
				return;
			}
			TArray<AActor*> Actors;
			Raise = ScriptedConvertToActors(Managers, nullptr, Actors);
			if (!TestTrue(TEXT("Back to actors"), Raise.IsEmpty() && Actors.Num() == 1))
			{
				return;
			}
			TestTrue(TEXT("Transform survives the round trip"), Actors[0]->GetActorTransform().Equals(ActorTransform, 0.01));
			TestEqual(TEXT("No manager left"), CountManagers(Editor->World()), 0);
		});
	});

	Describe(TEXT("Selection"), [this]()
	{
		It(TEXT("selects instances by handle and reads them back in order; append keeps a selected actor, replace drops it"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle First = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			const FInstancedActorsInstanceHandle Second = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(200.0, 0.0, 0.0)
				, Raise);
			AActor* Actor = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(500.0, 0.0, 0.0), FRotator::ZeroRotator);
			if (!TestTrue(TEXT("Two instances")
				, UInstancedActorsEditorScriptingLibrary::IsLiveInstance(First) && UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Second))
				|| !TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
			GEditor->SelectActor(Actor, /*bInSelected*/true, /*bNotify*/false);

			Raise = CaptureRaise([&First, &Second]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ First, Second }, /*bAppend*/true);
			});
			TestTrue(TEXT("Append: no raise"), Raise.IsEmpty());
			TArray<FInstancedActorsInstanceHandle> Selected;
			Raise = CaptureRaise([&Selected]()
			{
				Selected = UInstancedActorsEditorScriptingLibrary::GetSelectedInstances();
			});
			TestTrue(TEXT("Read: no raise"), Raise.IsEmpty());
			if (TestEqual(TEXT("Two instances selected"), Selected.Num(), 2))
			{
				TestTrue(TEXT("In order"), Selected[0] == First && Selected[1] == Second);
			}
			TestTrue(TEXT("Append kept the actor"), Actor->IsSelected());

			Raise = CaptureRaise([&Second]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ Second }, /*bAppend*/false);
			});
			TestTrue(TEXT("Replace: no raise"), Raise.IsEmpty());
			Selected = UInstancedActorsEditorScriptingLibrary::GetSelectedInstances();
			TestTrue(TEXT("Only the second instance"), Selected.Num() == 1 && Selected[0] == Second);
			TestFalse(TEXT("Replace dropped the actor"), Actor->IsSelected());

			Raise = CaptureRaise([]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({}, /*bAppend*/false);
			});
			TestTrue(TEXT("Empty replace: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("Nothing selected"), UInstancedActorsEditorScriptingLibrary::GetSelectedInstances().IsEmpty());
		});

		It(TEXT("deselects a removed instance"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Kept = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			const FInstancedActorsInstanceHandle Removed = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FVector(200.0, 0.0, 0.0), Raise);
			if (!TestTrue(TEXT("Two instances")
				, UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Kept) && UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Removed)))
			{
				return;
			}
			SetLockInstanceLocation(*Removed.GetManager(), false);
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
			UInstancedActorsEditorScriptingLibrary::SelectInstances({ Kept, Removed }, /*bAppend*/false);
			const UTypedElementSelectionSet* SelectionSet = GEditor->GetSelectedActors()->GetElementSelectionSet();
			if (!TestEqual(TEXT("Both selected"), SelectionSet->GetNumSelectedElements(), 2))
			{
				return;
			}
			Raise = CaptureRaise([&Removed]()
			{
				UInstancedActorsEditorScriptingLibrary::RemoveActorInstance(Removed, /*bDestroyManagerIfEmpty*/false);
			});
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestEqual(TEXT("Only the kept instance's element stays selected"), SelectionSet->GetNumSelectedElements(), 1);
			const TArray<FInstancedActorsInstanceHandle> Selected = UInstancedActorsEditorScriptingLibrary::GetSelectedInstances();
			TestTrue(TEXT("The kept instance"), Selected.Num() == 1 && Selected[0] == Kept);
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
		});

		It(TEXT("resolves a static mesh instance element and raises for an unset handle and an actor element"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AActor* Actor = Editor->World().SpawnActor<AInstancedActorsScriptingTestMeshActor>(FVector(500.0, 0.0, 0.0), FRotator::ZeroRotator);
			const AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestNotNull(TEXT("Actor"), Actor))
			{
				return;
			}
			UInstancedStaticMeshComponent* PreviewComponent = FindFirstPreview(Handle.GetInstanceActorDataChecked());
			if (!TestNotNull(TEXT("Preview component"), PreviewComponent))
			{
				return;
			}
			const FSMInstanceId SMInstance{ PreviewComponent, Handle.GetIndex() };

			FInstancedActorsInstanceHandle Resolved;
			Raise = CaptureRaise([&Resolved, &SMInstance]()
			{
				Resolved = UInstancedActorsEditorScriptingLibrary::GetInstanceFromElementHandle(
					UEngineElementsLibrary::K2_AcquireEditorSMInstanceElementHandle(SMInstance.ISMComponent, SMInstance.InstanceIndex));
			});
			TestTrue(TEXT("Instance element: no raise"), Raise.IsEmpty());
			TestTrue(TEXT("Instance element resolves to the handle"), Resolved == Handle);

			Raise = CaptureRaise([&Resolved]()
			{
				Resolved = UInstancedActorsEditorScriptingLibrary::GetInstanceFromElementHandle(FScriptTypedElementHandle());
			});
			TestTrue(TEXT("Unset handle: raise"), Raise.Contains(TEXT("is not set")));
			Raise = CaptureRaise([&Resolved, Actor]()
			{
				Resolved = UInstancedActorsEditorScriptingLibrary::GetInstanceFromElementHandle(
					UEngineElementsLibrary::K2_AcquireEditorActorElementHandle(Actor));
			});
			TestTrue(TEXT("Actor element: raise"), Raise.Contains(TEXT("not an Instanced Actors instance")));
			TestFalse(TEXT("Actor element: no handle"), Resolved.IsValid());

			// the instance's element outlives a removal: the element then resolves to nothing, the slot lookup to a dead handle
			const FScriptTypedElementHandle Element = UEngineElementsLibrary::K2_AcquireEditorSMInstanceElementHandle(SMInstance.ISMComponent
				, SMInstance.InstanceIndex);
			SetLockInstanceLocation(*Handle.GetManager(), false);
			TestTrue(TEXT("Removed"), ScriptedRemove(Handle, Raise, /*bDestroyManagerIfEmpty*/false));
			Raise = CaptureRaise([&Resolved, &Element]()
			{
				Resolved = UInstancedActorsEditorScriptingLibrary::GetInstanceFromElementHandle(Element);
			});
			TestTrue(TEXT("Removed slot element: raise"), Raise.Contains(TEXT("names no live instance of")));
			TestFalse(TEXT("Removed slot element: no handle"), Resolved.IsValid());
		});

		It(TEXT("raises before selecting for a removed slot"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Live = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			const FInstancedActorsInstanceHandle Removed = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(200.0, 0.0, 0.0)
				, Raise);
			if (!TestNotNull(TEXT("Manager"), Removed.GetManager()))
			{
				return;
			}
			SetLockInstanceLocation(*Removed.GetManager(), false);
			TestTrue(TEXT("Removed"), ScriptedRemove(Removed, Raise, /*bDestroyManagerIfEmpty*/false));
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
			Raise = CaptureRaise([&Live, &Removed]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ Live, Removed }, /*bAppend*/false);
			});
			TestTrue(TEXT("Removed slot: raise"), Raise.Contains(TEXT("Instances[1] does not name a live instance")));
			TestTrue(TEXT("Removed slot: nothing selected"), UInstancedActorsEditorScriptingLibrary::GetSelectedInstances().IsEmpty());
		});

		It(TEXT("raises before selecting for a class without a preview mesh"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Live = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			const FInstancedActorsInstanceHandle NoMesh = ScriptedAdd(AInstancedActorsScriptingTestEmptyActor::StaticClass(), FVector(300.0, 0.0, 0.0)
				, Raise);
			GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
			Raise = CaptureRaise([&Live, &NoMesh]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ Live, NoMesh }, /*bAppend*/false);
			});
			TestTrue(TEXT("No preview mesh: raise"), Raise.Contains(TEXT("has no static mesh preview")));
			TestTrue(TEXT("No preview mesh: nothing selected"), UInstancedActorsEditorScriptingLibrary::GetSelectedInstances().IsEmpty());
		});

		It(TEXT("raises while instance elements are disabled"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Live = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			FTestConsoleVariable InstanceElements(TEXT("TypedElements.EnableSMInstanceElements"));
			InstanceElements.Set(TEXT("0"));
			Raise = CaptureRaise([&Live]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ Live }, /*bAppend*/false);
			});
			TestTrue(TEXT("Instance elements disabled: raise"), Raise.Contains(TEXT("EnableSMInstanceElements")));
		});

		It(TEXT("raises for a game-world manager"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world fixture"), Game.IsReady()))
			{
				return;
			}
			const FString Raise = CaptureRaise([&Game]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ Game.Handle }, /*bAppend*/false);
			});
			TestTrue(TEXT("Game world: raise"), Raise.Contains(TEXT("not in an editor level")));
		});

		It(TEXT("raises for a destroyed manager"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Live = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Live.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager) || !TestTrue(TEXT("Manager destroyed"), Editor->World().DestroyActor(Manager)))
			{
				return;
			}
			Raise = CaptureRaise([&Live]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ Live }, /*bAppend*/false);
			});
			TestTrue(TEXT("Destroyed manager: raise"), Raise.Contains(TEXT("its manager is gone")));
		});

		It(TEXT("raises for a manager in a preview world"), [this]()
		{
			// an EditorPreview world is of the wrong type even though it is not a game world
			FScopedPreviewWorld Preview(TEXT("InstancedActorsScriptingSelectPreviewWorld"));
			UWorld* PreviewWorld = Preview.Get();
			if (!TestNotNull(TEXT("Preview world"), PreviewWorld))
			{
				return;
			}
			AInstancedActorsManager* PreviewManager = PreviewWorld->SpawnActor<AInstancedActorsManager>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (!TestNotNull(TEXT("Preview manager"), PreviewManager))
			{
				return;
			}
			UInstancedActorsData& PreviewData = PreviewManager->GetOrCreateActorInstanceData(AInstancedActorsScriptingTestMeshActor::StaticClass()
				, FInstancedActorsTagSet(), /*bCreateEditorPreviewISMCs*/false);
			const FInstancedActorsInstanceHandle PreviewInstance = PreviewData.AddInstance(FTransform::Identity, /*bWorldSpace*/true);
			if (!TestTrue(TEXT("Preview instance"), PreviewInstance.IsValid()))
			{
				return;
			}
			const FString Raise = CaptureRaise([&PreviewInstance]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ PreviewInstance }, /*bAppend*/false);
			});
			TestTrue(TEXT("Preview world: raise"), Raise.Contains(TEXT("not in an editor level")));
		});

		It(TEXT("drops a selected element whose instance was removed from the read-back"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Kept = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			const FInstancedActorsInstanceHandle Gone = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(200.0, 0.0, 0.0)
				, Raise);
			const bool bBothLive = UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Kept)
				&& UInstancedActorsEditorScriptingLibrary::IsLiveInstance(Gone);
			if (!TestTrue(TEXT("Two instances"), bBothLive) || !TestNotNull(TEXT("Manager"), Kept.GetManager()))
			{
				return;
			}
			ON_SCOPE_EXIT
			{
				GEditor->SelectNone(/*bNoteSelectionChange*/false, /*bDeselectBSPSurfs*/true);
			};
			Raise = CaptureRaise([&Kept, &Gone]()
			{
				UInstancedActorsEditorScriptingLibrary::SelectInstances({ Kept, Gone }, /*bAppend*/false);
			});
			TestTrue(TEXT("Select raised nothing"), Raise.IsEmpty());
			if (!TestEqual(TEXT("Selected count"), UInstancedActorsEditorScriptingLibrary::GetSelectedInstances().Num(), 2))
			{
				return;
			}
			SetLockInstanceLocation(*Kept.GetManager(), false);
			TestTrue(TEXT("Removed"), ScriptedRemove(Gone, Raise, /*bDestroyManagerIfEmpty*/false));
			const TArray<FInstancedActorsInstanceHandle> Selected = UInstancedActorsEditorScriptingLibrary::GetSelectedInstances();
			TestTrue(TEXT("Only the live one is read back"), Selected.Num() == 1 && Selected[0] == Kept);
		});
	});

	Describe(TEXT("GetManagerAudit"), [this]()
	{
		It(TEXT("counts live and free instances of an editor-world manager"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle First = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			const FInstancedActorsInstanceHandle Second = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(200.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = First.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			SetLockInstanceLocation(*Manager, false);
			TestTrue(TEXT("Removed"), ScriptedRemove(Second, Raise, /*bDestroyManagerIfEmpty*/false));

			FInstancedActorsManagerAudit Audit;
			Raise = CaptureRaise([&Audit, Manager]()
			{
				Audit = UInstancedActorsEditorScriptingLibrary::GetManagerAudit(Manager);
			});
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestEqual(TEXT("One live instance"), Audit.NumValidInstances, 1);
			TestEqual(TEXT("One free instance"), Audit.NumFreeInstances, 1);
			TestFalse(TEXT("No entities in the editor"), Audit.bHasSpawnedEntities);
			if (TestEqual(TEXT("One class"), Audit.PerClass.Num(), 1))
			{
				TestEqual(TEXT("Class"), Audit.PerClass[0].ActorClass.Get(), AInstancedActorsScriptingTestMeshActor::StaticClass());
				TestEqual(TEXT("Data object"), Audit.PerClass[0].InstanceData.Get(), First.GetInstanceActorData());
				TestTrue(TEXT("Bounds valid"), Audit.PerClass[0].LocalBounds.IsValid != 0);
				TestTrue(TEXT("Settings not compiled in the editor"), Audit.PerClass[0].CompiledSettings.IsEmpty());
			}
		});

		It(TEXT("works on a game-world manager before BeginPlay"), [this]()
		{
			FGameWorldFixture Game;
			if (!TestTrue(TEXT("Game world fixture"), Game.IsReady()))
			{
				return;
			}
			FInstancedActorsManagerAudit Audit;
			const FString Raise = CaptureRaise([&Audit, &Game]()
			{
				Audit = UInstancedActorsEditorScriptingLibrary::GetManagerAudit(Game.Manager);
			});
			TestTrue(TEXT("No raise"), Raise.IsEmpty());
			TestEqual(TEXT("One live instance"), Audit.NumValidInstances, 1);
			TestFalse(TEXT("No entities before BeginPlay"), Audit.bHasSpawnedEntities);
		});

		It(TEXT("raises for a null manager"), [this]()
		{
			FInstancedActorsManagerAudit Audit;
			const FString Raise = CaptureRaise([&Audit]()
			{
				Audit = UInstancedActorsEditorScriptingLibrary::GetManagerAudit(nullptr);
			});
			TestTrue(TEXT("Raise names the manager"), Raise.Contains(TEXT("Manager is None")));
			TestEqual(TEXT("Empty audit"), Audit.PerClass.Num(), 0);
		});

		It(TEXT("raises for a destroyed manager"), [this]()
		{
			FString Raise;
			const FInstancedActorsInstanceHandle Handle = ScriptedAdd(AInstancedActorsScriptingTestMeshActor::StaticClass(), FVector(100.0, 0.0, 0.0)
				, Raise);
			AInstancedActorsManager* Manager = Handle.GetManager();
			if (!TestNotNull(TEXT("Manager"), Manager))
			{
				return;
			}
			TestTrue(TEXT("Manager destroyed"), Editor->World().DestroyActor(Manager));
			FInstancedActorsManagerAudit Audit;
			Raise = CaptureRaise([&Audit, Manager]()
			{
				Audit = UInstancedActorsEditorScriptingLibrary::GetManagerAudit(Manager);
			});
			TestTrue(TEXT("Raise names the destroyed manager"), Raise.Contains(TEXT("is destroyed")));
			TestEqual(TEXT("Empty audit"), Audit.PerClass.Num(), 0);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
