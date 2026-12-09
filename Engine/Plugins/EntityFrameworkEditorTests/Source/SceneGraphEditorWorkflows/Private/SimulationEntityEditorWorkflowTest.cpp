// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/Build.h"

#if WITH_AUTOMATION_WORKER

#include "CoreGlobals.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "HAL/FileManager.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Interfaces/IMainFrameModule.h"
#include "LevelEditor.h"
#include "Misc/AutomationTest.h"
#include "SceneGraphUtil.h"
#include "SLevelViewport.h"
#include "Templates/SharedPointer.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "SimulationEntityEditorWorkflowTest"


// Macro for early exit from test function when something is not right 
// 'expr' should return true for test to continue
// Always use when not abotring the test could lead to a crash - better when debugging and running on horde
#define REQUIRE(expr) if(!(expr))  { \
	AddError(FString::Printf(TEXT("Test aborted - required expression is false: '%s'"), TEXT(#expr))); \
	return; }

namespace FSimulationEntityEditorWorkflowTest
{

	// Package path relative to the engine directory
	const TCHAR* FullPackagePath = TEXT(
		"Plugins/EntityFrameworkEditorTests/Content/SceneGraphEditorWorkflows");
	const TCHAR* TestMapName = TEXT("EntityEditorWorkflowTestLevel.umap");

	namespace Helpers
	{
		// Helper functions for concurrency
		template <typename Functor, typename ResultType = std::invoke_result_t<Functor>>
		TFuture<ResultType> ExecuteOnGameThread(Functor&& Function)
		{
			TPromise<ResultType> Promise;
			TFuture<ResultType> Future = Promise.GetFuture();
			auto FunctionWrapper = [MovedPromise = MoveTemp(Promise), Function]() mutable
			{
				if constexpr (std::is_void_v<ResultType>)
				{
					Function();
					MovedPromise.SetValue();
				}
				else
				{
					MovedPromise.SetValue(Function());
				}
			};

			if (!IsInGameThread())
			{
				// The global ExecuteOnGameThread in Ticker.h makes sure tasks are run at a point with minimal interference
				::ExecuteOnGameThread(UE_SOURCE_LOCATION, MoveTemp(FunctionWrapper));
			}
			else
			{
				FunctionWrapper();
			}
			return Future;
		}

		template <typename Functor, typename ResultType = std::invoke_result_t<Functor>>
		ResultType ExecuteOnGameThread_Sync(Functor&& Function)
		{
			TFuture<ResultType> Future = ExecuteOnGameThread(MoveTemp(Function));
			return Future.Get();
		}
		
		void LoadMap()
		{
			check(IsInGameThread());
			FString TestMapPath = FPaths::EngineDir() / FullPackagePath / TestMapName;
			FEditorFileUtils::LoadMap(TestMapPath, false, false);
		}


		TArray<TNotNull<verse::entity*>> GetRootEntityInstancesInWorld(const UWorld* World)
		{
			auto Operation = [World]()
			{
				TArray<UObject*> Results;
				constexpr bool bIncludeDerivedClasses = true;
				GetObjectsOfClass(verse::entity::StaticClass(), Results, bIncludeDerivedClasses,
								  RF_DefaultSubObject | RF_ArchetypeObject);

				TArray<TNotNull<verse::entity*>> Result;
				for (UObject* Obj : Results)
				{
					TNotNull<verse::entity*> Entity = CastChecked<verse::entity>(Obj);
					if (World == Obj->GetWorld() &&
						IsValid(Entity) && // Skip garbage collected objects
						!Entity->IsRootEntity() &&
						(!Entity->GetParentNative() || Entity->GetParentNative()->IsRootEntity()))
					{
						Result.Add(Entity);
					}
				}
				return Result;
			};
			
			if (IsInGameThread())
			{
				return Operation();
			}
			else
			{
				return ExecuteOnGameThread_Sync(Operation);
			}
		}

		UWorld* GetTestWorld()
		{
			// Note: Not actually sure GWorld is the best option but has been used elsewhere in tests
			// Future would be better to be specific.
			// Helper here to avoid assertions in debug mode attempting to get GWorld
			UWorld* World = Helpers::ExecuteOnGameThread_Sync([](){ return GWorld.GetReference(); });
			return World;
		}
		
		int32 CountRootEntityInstanceInWorld(const UWorld* World)
		{
			return GetRootEntityInstancesInWorld(World).Num();
		}

		int32 GetNumOwnedEntities(TNotNull<verse::entity*> Entity)
		{
			auto Operation = [&Entity]()
			{
				return FEntityAutomationAccess::GetNumOwnedEntities(Entity);
			};
			
			if (IsInGameThread())
			{
				return Operation();
			}
			else
			{
				return ExecuteOnGameThread_Sync(Operation);
			}
		}
	}
	
	BEGIN_DEFINE_SPEC(FSimulationEntityEditorWorkflowTestFixture, "SceneGraph.EditorWorkflows", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
		TArray<TSharedRef<SWindow>> HiddenWindows;
		TSharedPtr<SWindow> MainWindow;

		// Saves current level to a temp map, closes it (with NewMap) and loads again
		struct FUnloadMapContext
		{
			~FUnloadMapContext()
			{
				Helpers::ExecuteOnGameThread_Sync([this]()
				{
					GEditor->NewMap();
					IFileManager::Get().DeleteDirectory(*PathToDelete, false, true);
				});
			}

			FString PathToDelete;
		};

		[[nodiscard]] bool ReloadMap(UWorld* World, FUnloadMapContext& OutUnloadMapContext)
		{
			const FString PackageName = TEXT("/Game/EntityEditorWorkflowTest/TestMap");
			const FString SaveFilename = FPackageName::LongPackageNameToFilename(PackageName, FPackageName::GetMapPackageExtension());

			OutUnloadMapContext.PathToDelete = FPaths::GetPath(SaveFilename);

			if (!TestNull("Map path to save should not be used up", Helpers::ExecuteOnGameThread_Sync([=](){ return FindPackage(nullptr, *FPackageName::FilenameToLongPackageName(SaveFilename)); }) ))
			{
				return false;
			}
			
			if (!Helpers::ExecuteOnGameThread_Sync([=]() { return FEditorFileUtils::SaveMap(World, SaveFilename); }))
			{
				return false;
			}

			UPackage* SavedMapPackage = Helpers::ExecuteOnGameThread_Sync([=](){ return FindPackage(nullptr, *FPackageName::FilenameToLongPackageName(SaveFilename)); });
			if (!TestNotNull("Package with save file name", SavedMapPackage))
			{
				return false;
			}

			if (!Helpers::ExecuteOnGameThread_Sync([](){ return GEditor->NewMap(); }))
			{
				return false;
			}

			return Helpers::ExecuteOnGameThread_Sync([Filename=SaveFilename]()
			{
				return FEditorFileUtils::LoadMap(Filename, false, false);
			});
		}

	END_DEFINE_SPEC(FSimulationEntityEditorWorkflowTestFixture)

	void FSimulationEntityEditorWorkflowTestFixture::Define()
	{
		// All tests expect `BeforeEach` to finish without errors 
		// i.e. failure in a `BeforeEach` would stop `It` from executing, i.e. 
		bEnableSkipIfError = true;

		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);
		});

		AfterEach(EAsyncExecution::ThreadPool, [this]()
		{
			Helpers::ExecuteOnGameThread_Sync([this](){ 
				// Reset map to clear any prefab instances referencing temporary prefab assets 
				GEditor->NewMap();
			});
		});

		AfterEach([this]()
		{
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("Simulation Entity", [this]()
		{
			BeforeEach([this]()
			{
				Helpers::LoadMap();

				UWorld* World = Helpers::GetTestWorld();

				IMainFrameModule& MainFrameModule = FModuleManager::LoadModuleChecked<IMainFrameModule>(
					TEXT("MainFrame"));

				TArray<TSharedRef<SWindow>> Windows;
				FSlateApplication::Get().GetAllVisibleWindowsOrdered(Windows);

				UAssetEditorSubsystem* AssetEditorSubsystem = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>();
				AssetEditorSubsystem->CloseAllAssetEditors();

				MainWindow = MainFrameModule.GetParentWindow();
				HiddenWindows.Empty();

				// Hide all windows except for the main window
				for (TSharedRef<SWindow>& Window : Windows)
				{
					if (Window != MainWindow)
					{
						HiddenWindows.Add(Window);
						Window->HideWindow();
					}
				}

				FSlateApplication::Get().SetAllUserFocus(MainWindow);

				// Make LevelEditor Tab active by default
				FLevelEditorModule& LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>("LevelEditor");
				LevelEditor.GetLevelEditorTab()->ActivateInParent(SetDirectly);
			});

			AfterEach([this]()
			{
				for (TSharedRef<SWindow>& Window : HiddenWindows)
				{
					Window->ShowWindow();
				}
				HiddenWindows.Empty();
				MainWindow = nullptr;

				// Reload the map, will discard changes
				Helpers::LoadMap();
			});

			It("Simulation Entity is Automatically Created", [this]()
			{
				ASimulationEntity* SimEntityActor = ASimulationEntity::GetSimulationEntityActor(Helpers::GetTestWorld());
				TestNotNull(TEXT("The simulation entity actor was not automatically created"), SimEntityActor);
			});

			It("Simulation Entity is Cleaned Up When the Map Reloads", [this]()
			{
				
				TWeakObjectPtr<ASimulationEntity> SimEntityActor = ASimulationEntity::GetSimulationEntityActor(Helpers::GetTestWorld());
				TestNotNull(TEXT("The simulation entity actor was not automatically created"), SimEntityActor.Get());

				// Unload the previous map, which should release all references to the root simulation entity
				Helpers::LoadMap();

				TestNull(TEXT("The simulation entity was not released when the map reloaded"), SimEntityActor.Get());
			});

			It("Each Map Gets Its Own Simulation Entity", [this]()
			{
				ASimulationEntity* FirstMapSimEntityActor = ASimulationEntity::GetSimulationEntityActor(Helpers::GetTestWorld());
				TestNotNull(TEXT("The simulation entity actor was not automatically created for the first map"), FirstMapSimEntityActor);

				// For the map to unload and create a new one. This should result in a brand new simulation entity for the new map.
				Helpers::LoadMap();

				ASimulationEntity* SecondMapSimEntityActor = ASimulationEntity::GetSimulationEntityActor(Helpers::GetTestWorld());
				TestNotNull(TEXT("The simulation entity actor was not automatically created for the second map"), SecondMapSimEntityActor);

				TestNotSame(TEXT("The simulation entity was reused when it should have been recreated"), FirstMapSimEntityActor, SecondMapSimEntityActor);
			});
		});
	}

}

#undef REQUIRE
#undef LOCTEXT_NAMESPACE

#endif // WITH_AUTOMATION_WORKER 
