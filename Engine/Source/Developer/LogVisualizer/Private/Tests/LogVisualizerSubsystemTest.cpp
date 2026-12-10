// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Scripting/LogVisualizerSubsystem.h"

#include "Tests/LogVisualizerSubsystemTestActor.h"
#include "VisualLogger/VisualLoggerDefines.h"

#if WITH_DEV_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && UE_DEBUG_RECORDING_USING_VLOG

#include "AI/NavigationSystemBase.h"
#include "AutoRTFM.h"
#include <limits>

#include "Blueprint/ScriptExceptionCapture.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "LogVisualizerPublic.h"
#include "LogVisualizerSessionSettings.h"
#include "LogVisualizerSettings.h"
#include "LogVisualizerStore.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/MemoryWriter.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerCategoryFilter.h"
#include "VisualLogger/VisualLoggerCustomVersion.h"
#include "VisualLogger/VisualLoggerRecordingLibrary.h"
#include "VisualLogger/VisualLoggerTypes.h"
#include "VisualLoggerDatabase.h"
#include "Widgets/Docking/SDockTab.h"

DEFINE_LOG_CATEGORY_STATIC(LogVisualLoggerScriptingTest, Log, All);

namespace UE::LogVisualizer::Tests
{
	// Pins the on-disk old-custom-version frame tag of VisualLoggerTypes.cpp.
	constexpr int32 OldCustomVersionFrameTag = static_cast<int32>(0xAFAFFAFA);

	// The message Func raised through RaiseScriptError, empty when it raised nothing.
	FString CaptureRaise(TFunctionRef<void()> Func)
	{
		FScopedScriptExceptionCapture Capture;
		FScopedScriptExceptionCapture::CallWithinScriptContext([&Func]() { Func(); });
		return Capture.GetCapturedMessage();
	}

	/**
	 * A recording session the tests write into: a Game world with one actor owner, a counting clock so every Log call is its own entry,
	 * the test category forced to record, and data capture on.
	 * On destruction it restores what can be read back: the recording, trace and capture flags, the category filter state,
	 * the persisted filters' load latch, the settings it touched (Ignore Trivial Logs and its threshold included),
	 * and each world's players-only flags it touched.
	 * It cannot restore the store (cleared on both ends), a file recording in progress (stopped), the capture cap or a custom time stamp function.
	 */
	class FRecordingFixture
	{
	public:
		FRecordingFixture()
		{
			AutoRTFM::UnreachableIfClosed("Visual Logger test fixtures never run in a transaction");
			FVisualLogger& Logger = FVisualLogger::Get();
			bWasRecording = FVisualLogger::IsRecording();
			bWasRecordingToTrace = Logger.IsRecordingToTrace();
			bWasCaptureEnabled = ULogVisualizerSubsystem::IsDataCaptureEnabled();
			bWasWindowCapturing = UE::LogVisualizer::Private::FLogVisualizerStore::Get().IsWindowCaptureEnabled();
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (UWorld* ContextWorld = Context.World())
				{
					// bit-fields cannot bind to the non-const lvalue reference TTuple's forwarding constructor deduces
					const bool bSavedPlayersOnly = ContextWorld->bPlayersOnly;
					const bool bSavedPlayersOnlyPending = ContextWorld->bPlayersOnlyPending;
					SavedPlayersOnly.Add(ContextWorld, TPair<bool, bool>(bSavedPlayersOnly, bSavedPlayersOnlyPending));
				}
			}
			bWasLoggingDisabled = GEngine->bDisableAILogging;
			bWasBlockingAllCategories = Logger.IsBlockedForAllCategories();
			bWasUsingVerbosityFilter = FVisualLogger::IsUsingVerbosityFilterWhenRecording();
			bWasUsingUniqueNames = Logger.IsUsingUniqueNames();
			bHadCategoryState = FVisualLogger::ReadCategoryFilterPackedState(CategoryName(), SavedCategoryState);
			SavedFilters = FVisualLoggerFilters::Get();
			bWasUsingPlayersOnlyForPause = GetMutableDefault<ULogVisualizerSettings>()->bUsePlayersOnlyForPause;
			bWereGraphsEnabled = GetDefault<ULogVisualizerSessionSettings>()->bEnableGraphsVisualization;
			bWasResettingWithNewSession = GetMutableDefault<ULogVisualizerSettings>()->bResetDataWithNewSession;
			bWasIgnoringTrivialLogs = GetDefault<ULogVisualizerSettings>()->bIgnoreTrivialLogs;
			SavedTrivialLogsThreshold = GetDefault<ULogVisualizerSettings>()->TrivialLogsThreshold;
			// read before the ClearData below, which can load the persisted filters and latch the load
			bWerePersistentFiltersLoaded = UE::LogVisualizer::Private::FLogVisualizerStore::Get().ArePersistentFiltersLoaded();

			Logger.SetIsRecording(false);
			ULogVisualizerSubsystem::ClearData();
			GEngine->bDisableAILogging = false;
			Logger.BlockAllCategories(false);
			FVisualLogger::SetUseVerbosityFilterWhenRecordingState(false);
			FVisualLogger::SetCategoryShouldRecord(CategoryName(), true);
			Logger.SetGetTimeStampFunc([this](const UObject*) { return static_cast<double>(Clock); });
			GetMutableDefault<ULogVisualizerSettings>()->bResetDataWithNewSession = false;

			const FName WorldName = MakeUniqueObjectName(nullptr, UWorld::StaticClass(), TEXT("VisualLoggerScriptingTestWorld")
				, EUniqueObjectNameOptions::GloballyUnique);
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Game);
			const UWorld::InitializationValues IVS = UWorld::InitializationValues()
				.CreatePhysicsScene(false).ShouldSimulatePhysics(false).CreateNavigation(false).CreateAISystem(false);
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, WorldName, GetTransientPackage(), /*bAddToRoot*/ true
				, SP_NumPlatforms, &IVS);
			WorldContext.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			Owner = World->SpawnActor<ALogVisualizerSubsystemTestActor>();

			IFileManager::Get().MakeDirectory(*FileDirectory(), /*Tree*/ true);

			// an open Visual Logger window is a second intake client, which the capture cases drive themselves
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetWindowCaptureEnabled(false);
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true);
			Logger.SetIsRecording(true);
		}

		~FRecordingFixture()
		{
			AutoRTFM::UnreachableIfClosed("Visual Logger test fixtures never run in a transaction");
			FVisualLogger& Logger = FVisualLogger::Get();
			Logger.SetIsRecording(false);
			// a recording stop can stop the trace device's file with the trace flag still set, so the flag is cleared before its restore
			Logger.SetIsRecordingToTrace(false);
			Logger.SetIsRecordingToTrace(bWasRecordingToTrace);
			ULogVisualizerSubsystem::SetDataCaptureEnabled(false);
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().ResetData();
			FVisualLoggerFilters::Get().InitWith(SavedFilters);
			// the clear removed the log category widgets of an open window's filter bar, which come back only through these events
			for (const FCategoryFilter& Filter : SavedFilters.Categories)
			{
				if (!UE::LogVisualizer::Private::IsGraphFilterName(Filter.CategoryName))
				{
					FVisualLoggerFilters::Get().OnFilterCategoryAdded.Broadcast(Filter.CategoryName
						, static_cast<ELogVerbosity::Type>(Filter.LogVerbosity));
				}
			}
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetPersistentFiltersLoaded(bWerePersistentFiltersLoaded);
			Logger.SetGetTimeStampFunc(TFunction<double(const UObject*)>());

			for (AActor* Actor : FActorRange(World))
			{
				if (Actor)
				{
					Actor->RouteEndPlay(EEndPlayReason::LevelTransition);
				}
			}
			GEngine->ShutdownWorldNetDriver(World);
			World->DestroyWorld(/*bInformEngineOfWorld*/ true);
			GEngine->DestroyWorldContext(World);
			World->RemoveFromRoot();
			Logger.Cleanup(World);

			for (const TPair<TWeakObjectPtr<UWorld>, TPair<bool, bool>>& Saved : SavedPlayersOnly)
			{
				if (UWorld* ContextWorld = Saved.Key.Get())
				{
					ContextWorld->bPlayersOnly = Saved.Value.Key;
					ContextWorld->bPlayersOnlyPending = Saved.Value.Value;
				}
			}

			IFileManager::Get().DeleteDirectory(*FileDirectory(), /*RequireExists*/ false, /*Tree*/ true);

			GEngine->bDisableAILogging = bWasLoggingDisabled;
			Logger.BlockAllCategories(bWasBlockingAllCategories);
			FVisualLogger::SetUseVerbosityFilterWhenRecordingState(bWasUsingVerbosityFilter);
			Logger.SetUseUniqueNames(bWasUsingUniqueNames);
			if (bHadCategoryState)
			{
				FVisualLogger::ApplyFilterToCategory(CategoryName(), SavedCategoryState, static_cast<uint16>(UE::VisualLogger::EFilterField::All));
			}
			GetMutableDefault<ULogVisualizerSettings>()->bUsePlayersOnlyForPause = bWasUsingPlayersOnlyForPause;
			GetMutableDefault<ULogVisualizerSessionSettings>()->bEnableGraphsVisualization = bWereGraphsEnabled;
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetAutoScrollEnabled(false);
			GetMutableDefault<ULogVisualizerSettings>()->bResetDataWithNewSession = bWasResettingWithNewSession;
			GetMutableDefault<ULogVisualizerSettings>()->bIgnoreTrivialLogs = bWasIgnoringTrivialLogs;
			GetMutableDefault<ULogVisualizerSettings>()->TrivialLogsThreshold = SavedTrivialLogsThreshold;
			ULogVisualizerSubsystem::SetDataCaptureEnabled(bWasCaptureEnabled);
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetWindowCaptureEnabled(bWasWindowCapturing);
			Logger.SetIsRecording(bWasRecording);
		}

		static FName CategoryName()
		{
			return LogVisualLoggerScriptingTest.GetCategoryName();
		}

		static FString FileDirectory()
		{
			return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/VisualLogger"));
		}

		FString FilePath(const TCHAR* Name) const
		{
			return FileDirectory() / Name;
		}

		// One text entry for the owner at the next clock tick.
		void Log(const TCHAR* Text = TEXT("line"))
		{
			++Clock;
			UE_VLOG(Owner, LogVisualLoggerScriptingTest, Log, TEXT("%s"), Text);
		}

		// The owner's row name, after a flush.
		FName OwnerRow() const
		{
			return ULogVisualizerSubsystem::GetOwnerName(Owner);
		}

		// Every entry of the owner, unfiltered.
		TArray<FVisualLoggerRecordedEntry> AllEntries() const
		{
			return ULogVisualizerSubsystem::GetEntries(OwnerRow(), TNumericLimits<double>::Lowest(), TNumericLimits<double>::Max()
				, FVisualLoggerEntryQuery()).Entries;
		}

		// Entries recorded for the owner so far, as the store holds them.
		int32 NumOwnerEntries() const
		{
			return InfoOf(ULogVisualizerSubsystem::GetOwnerName(Owner)).NumEntries;
		}

		// GetOwners' row for Row, default-constructed when it lists none.
		static FVisualLoggerOwnerInfo InfoOf(const FName Row)
		{
			for (const FVisualLoggerOwnerInfo& Info : ULogVisualizerSubsystem::GetOwners())
			{
				if (Info.OwnerName == Row)
				{
					return Info;
				}
			}
			return FVisualLoggerOwnerInfo();
		}

		// A second owner that logs on the shared clock.
		AActor* SpawnSecondOwner()
		{
			return World->SpawnActor<ALogVisualizerSubsystemTestActor>();
		}

		bool WasResettingWithNewSession() const
		{
			return bWasResettingWithNewSession;
		}

		// The live filters as they were before the case.
		const FVisualLoggerFiltersData& GetSavedFilters() const
		{
			return SavedFilters;
		}

		// Puts back the user's values of the preferences the fixture overrides, before something saves the whole settings config.
		void RestoreSavedPreferences() const
		{
			ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
			Settings->bResetDataWithNewSession = bWasResettingWithNewSession;
			Settings->bIgnoreTrivialLogs = bWasIgnoringTrivialLogs;
			Settings->TrivialLogsThreshold = SavedTrivialLogsThreshold;
		}

		static const FVisualLoggerCategoryFilterInfo* FindCategory(const TArray<FVisualLoggerCategoryFilterInfo>& Filters, const FName Category)
		{
			return Filters.FindByPredicate([Category](const FVisualLoggerCategoryFilterInfo& Info) { return Info.Category == Category; });
		}

		UWorld* World = nullptr;
		AActor* Owner = nullptr;
		int32 Clock = 0;

	private:
		FVisualLoggerFiltersData SavedFilters;
		TMap<TWeakObjectPtr<UWorld>, TPair<bool, bool>> SavedPlayersOnly;
		bool bWasRecording = false;
		bool bWasRecordingToTrace = false;
		bool bWasCaptureEnabled = false;
		bool bWasWindowCapturing = false;
		bool bWasLoggingDisabled = false;
		bool bWasBlockingAllCategories = false;
		bool bWasUsingVerbosityFilter = false;
		bool bWasUsingUniqueNames = true;
		bool bHadCategoryState = false;
		uint32 SavedCategoryState = 0;
		bool bWasUsingPlayersOnlyForPause = true;
		bool bWereGraphsEnabled = false;
		bool bWasResettingWithNewSession = false;
		bool bWasIgnoringTrivialLogs = false;
		int32 SavedTrivialLogsThreshold = 0;
		bool bWerePersistentFiltersLoaded = false;
	};

	/**
	 * Opens the Visual Logger window for a case, or uses the one already open.
	 * A closing window saves the whole settings config and, with Persistent Filters on, the live filters as the persisted ones.
	 * So on destruction it puts back the user's preferences and the filters the window loaded before it closes a window it opened.
	 */
	class FScopedWindow
	{
	public:
		explicit FScopedWindow(const FRecordingFixture& InFixture)
			: Fixture(InFixture)
			, bWasOpen(ULogVisualizerSubsystem::IsWindowOpen())
		{
			ULogVisualizerSubsystem::OpenWindow();
			// what the window loaded from the persisted filters, marked in use so the closing save keeps every category
			LoadedFilters = FVisualLoggerFilters::Get();
			for (FCategoryFilter& Filter : LoadedFilters.Categories)
			{
				Filter.bIsInUse = true;
			}
			// the window's replay can list the test category, which the closing save would then persist for the user
			const FString TestCategory = FRecordingFixture::CategoryName().ToString();
			const auto IsTestCategory = [&TestCategory](const FCategoryFilter& Filter) { return Filter.CategoryName == TestCategory; };
			if (!Fixture.GetSavedFilters().Categories.ContainsByPredicate(IsTestCategory))
			{
				LoadedFilters.Categories.RemoveAll(IsTestCategory);
			}
		}

		~FScopedWindow()
		{
			if (bWasOpen)
			{
				return;
			}
			const FTabId WindowTab(UE::LogVisualizer::Private::FLogVisualizerStore::WindowTabName);
			if (const TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(WindowTab))
			{
				Fixture.RestoreSavedPreferences();
				FVisualLoggerFilters::Get().InitWith(LoadedFilters);
				Tab->RequestCloseTab();
			}
		}

	private:
		const FRecordingFixture& Fixture;
		FVisualLoggerFiltersData LoadedFilters;
		bool bWasOpen = false;
	};

	// Two owners of different classes, each with one entry: the fixture's owner and a plain actor.
	struct FTwoClassOwners
	{
		explicit FTwoClassOwners(FRecordingFixture& Fixture)
		{
			Plain = Fixture.World->SpawnActor<AActor>();
			Fixture.Log();
			++Fixture.Clock;
			UE_VLOG(Plain, LogVisualLoggerScriptingTest, Log, TEXT("plain"));
			TestRow = Fixture.OwnerRow();
			PlainRow = ULogVisualizerSubsystem::GetOwnerName(Plain);
			TestClass = Fixture.Owner->GetClass()->GetName();
			PlainClass = Plain->GetClass()->GetName();
		}

		AActor* Plain = nullptr;
		FName TestRow;
		FName PlainRow;
		FString TestClass;
		FString PlainClass;
	};

	/**
	 * Persists Categories as the only persisted category filters, with bPersistentFilters on.
	 * On destruction it puts the user's persisted filters back.
	 * The live filters are left as they were, and the next script filter call loads the persisted ones.
	 * Every save writes the whole settings config, so the user's bResetDataWithNewSession replaces the fixture's override meanwhile.
	 */
	class FScopedPersistedFilters
	{
	public:
		FScopedPersistedFilters(const FRecordingFixture& Fixture, const TArray<FCategoryFilter>& Categories)
		{
			ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
			bWasPersistent = Settings->bPersistentFilters;
			Settings->bResetDataWithNewSession = Fixture.WasResettingWithNewSession();
			// the persisted set is reachable only through the live filters, and a save keeps only the categories in use
			const FVisualLoggerFiltersData LiveBefore = FVisualLoggerFilters::Get();
			Settings->bPersistentFilters = true;
			Settings->LoadPersistentData();
			SavedPersisted = FVisualLoggerFilters::Get();
			for (FCategoryFilter& Filter : SavedPersisted.Categories)
			{
				Filter.bIsInUse = true;
			}
			FVisualLoggerFiltersData Persisted = SavedPersisted;
			Persisted.Categories = Categories;
			for (FCategoryFilter& Filter : Persisted.Categories)
			{
				Filter.bIsInUse = true;
			}
			FVisualLoggerFilters::Get().InitWith(Persisted);
			Settings->SavePersistentData();
			FVisualLoggerFilters::Get().InitWith(LiveBefore);
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetPersistentFiltersLoaded(false);
		}

		~FScopedPersistedFilters()
		{
			ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
			FVisualLoggerFilters::Get().InitWith(SavedPersisted);
			Settings->bPersistentFilters = true;
			Settings->SavePersistentData();
			Settings->bPersistentFilters = bWasPersistent;
			Settings->SaveConfig();
			Settings->bResetDataWithNewSession = false;
		}

		// A persisted category filter named Name.
		static FCategoryFilter MakeCategory(const TCHAR* Name, const bool bEnabled)
		{
			FCategoryFilter Filter;
			Filter.CategoryName = Name;
			Filter.LogVerbosity = ELogVerbosity::Log;
			Filter.Enabled = bEnabled;
			return Filter;
		}

	private:
		FVisualLoggerFiltersData SavedPersisted;
		bool bWasPersistent = false;
	};

	// Copies Path to a sibling file, cut to NumBytes when shorter than the source and padded with zero bytes past its end otherwise.
	FString CopyResized(const FString& Path, const TCHAR* Name, const int64 NumBytes)
	{
		TArray<uint8> Bytes;
		FFileHelper::LoadFileToArray(Bytes, *Path);
		Bytes.SetNumZeroed(static_cast<int32>(NumBytes));
		const FString NewPath = FPaths::GetPath(Path) / Name;
		FFileHelper::SaveArrayToFile(Bytes, *NewPath);
		return NewPath;
	}

	int64 FileSize(const FString& Path)
	{
		return IFileManager::Get().FileSize(*Path);
	}
}

BEGIN_DEFINE_SPEC(FLogVisualizerSubsystemSpec, "System.AI.Scripting.VisualLogger"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TUniquePtr<UE::LogVisualizer::Tests::FRecordingFixture> Fixture;
END_DEFINE_SPEC(FLogVisualizerSubsystemSpec)

void FLogVisualizerSubsystemSpec::Define()
{
	using namespace UE::LogVisualizer::Tests;

	BeforeEach([this]()
	{
		Fixture = MakeUnique<FRecordingFixture>();
	});

	AfterEach([this]()
	{
		Fixture.Reset();
	});

	Describe(TEXT("Data capture"), [this]()
	{
		It(TEXT("records a row for an owner that logs while capture is on, and nothing while it is off"), [this]()
		{
			Fixture->Log();
			TArray<FVisualLoggerOwnerInfo> Owners = ULogVisualizerSubsystem::GetOwners();
			if (!TestEqual(TEXT("one owner"), Owners.Num(), 1))
			{
				return;
			}
			TestEqual(TEXT("one entry"), Owners[0].NumEntries, 1);
			TestEqual(TEXT("class name"), Owners[0].ClassName, Fixture->Owner->GetClass()->GetFName());
			TestTrue(TEXT("display name set"), !Owners[0].DisplayName.IsNone());
			TestEqual(TEXT("first stamp"), Owners[0].FirstTimeStamp, 1.0);
			TestTrue(TEXT("visible without a window"), Owners[0].bVisibleInWindow);
			TestFalse(TEXT("not selected"), Owners[0].bSelected);
			TestEqual(TEXT("no current entry"), Owners[0].CurrentEntryIndex, -1);

			// the entry logged in the tick capture ends still belongs to the capture
			Fixture->Log();
			const int32 NumDevicesWithIntake = FVisualLogger::Get().GetDevices().Num();
			ULogVisualizerSubsystem::SetDataCaptureEnabled(false);
			TestFalse(TEXT("capture off"), ULogVisualizerSubsystem::IsDataCaptureEnabled());
			TestEqual(TEXT("intake device removed"), FVisualLogger::Get().GetDevices().Num(), NumDevicesWithIntake - 1);
			Fixture->Log();
			Owners = ULogVisualizerSubsystem::GetOwners();
			if (TestEqual(TEXT("store kept"), Owners.Num(), 1))
			{
				TestEqual(TEXT("entry logged before the switch was kept, the one after was dropped"), Owners[0].NumEntries, 2);
			}

			ULogVisualizerSubsystem::SetDataCaptureEnabled(true);
			Fixture->Log();
			TestEqual(TEXT("recorded again"), Fixture->NumOwnerEntries(), 3);
		});

		It(TEXT("keeps the intake's entries when the window closes while script capture stays on"), [this]()
		{
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetWindowCaptureEnabled(true);
			Fixture->Log();
			UVisualLoggerRecordingLibrary::FlushRecording();
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetWindowCaptureEnabled(false);
			TestTrue(TEXT("script capture keeps the intake"), UE::LogVisualizer::Private::FLogVisualizerStore::Get().IsIntakeRegistered());
			TestEqual(TEXT("the flushed entry survived the window client's close"), Fixture->NumOwnerEntries(), 1);
		});

		It(TEXT("discards the intake's entries when the window closes as the last client"), [this]()
		{
			ULogVisualizerSubsystem::SetDataCaptureEnabled(false);
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetWindowCaptureEnabled(true);
			TestTrue(TEXT("the window client registered the intake"), UE::LogVisualizer::Private::FLogVisualizerStore::Get().IsIntakeRegistered());
			// control: the same entry reaches the store when it is drained before the close
			Fixture->Log();
			UVisualLoggerRecordingLibrary::FlushRecording();
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().DrainPendingEntries();
			TestEqual(TEXT("drained entry stored"), FVisualLoggerDatabase::Get().NumberOfRows(), 1);
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().ResetData();
			Fixture->Log();
			UVisualLoggerRecordingLibrary::FlushRecording();
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetWindowCaptureEnabled(false);
			TestFalse(TEXT("intake gone"), UE::LogVisualizer::Private::FLogVisualizerStore::Get().IsIntakeRegistered());
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true);
			TestEqual(TEXT("nothing reached the store"), ULogVisualizerSubsystem::GetOwners().Num(), 0);
		});

		It(TEXT("drops the oldest entries past the cap"), [this]()
		{
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true, /*MaxEntries*/ 10);
			for (int32 Index = 0; Index < 15; ++Index)
			{
				Fixture->Log();
			}
			const TArray<FVisualLoggerOwnerInfo> Owners = ULogVisualizerSubsystem::GetOwners();
			if (!TestEqual(TEXT("one owner"), Owners.Num(), 1))
			{
				return;
			}
			// one drain past the cap trims to 90% of it
			TestEqual(TEXT("trimmed below the cap"), Owners[0].NumEntries, 9);
			TestEqual(TEXT("oldest dropped"), Owners[0].FirstTimeStamp, 7.0);
			TestEqual(TEXT("newest kept"), Owners[0].LastTimeStamp, 15.0);
		});

		It(TEXT("hides a row whose last visible entries the cap trims"), [this]()
		{
			for (int32 Index = 0; Index < 10; ++Index)
			{
				Fixture->Log();
			}
			const FName Row = Fixture->OwnerRow();
			FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
			FVisualLoggerDBRow& DBRow = Database.GetRowByName(Row);
			if (!TestEqual(TEXT("ten entries"), DBRow.GetItems().Num(), 10))
			{
				return;
			}
			// the window hides the entries its filters reject
			// without one, the newest five are hidden as it would hide them
			for (int32 Index = 5; Index < 10; ++Index)
			{
				DBRow.SetItemVisibility(Index, false);
			}
			if (!TestTrue(TEXT("visible while its oldest entries are"), Database.IsRowVisible(Row)))
			{
				return;
			}

			// 10 entries against a cap of 5 trim to the newest 4, all hidden
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true, /*MaxEntries*/ 5);
			if (TestEqual(TEXT("trimmed"), Database.GetRowByName(Row).GetItems().Num(), 4))
			{
				TestFalse(TEXT("hidden with its last visible entries"), Database.IsRowVisible(Row));
			}
		});

		It(TEXT("levels several owners down to 90% of the cap"), [this]()
		{
			const TArray<AActor*> Owners = { Fixture->Owner, Fixture->SpawnSecondOwner(), Fixture->SpawnSecondOwner() };
			for (int32 Index = 0; Index < 5; ++Index)
			{
				for (AActor* Actor : Owners)
				{
					++Fixture->Clock;
					UE_VLOG(Actor, LogVisualLoggerScriptingTest, Log, TEXT("line"));
				}
			}
			// naming the rows drains the intake under the fixture's default cap; the database is read directly from here on
			TArray<FName> Rows;
			for (AActor* Actor : Owners)
			{
				Rows.Add(ULogVisualizerSubsystem::GetOwnerName(Actor));
			}
			FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
			for (const FName Row : Rows)
			{
				if (!TestEqual(TEXT("five entries before the cap"), Database.GetRowByName(Row).GetItems().Num(), 5))
				{
					return;
				}
			}

			// 15 entries against a cap of 10 trim to 9, three each
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true, /*MaxEntries*/ 10);
			for (const FName Row : Rows)
			{
				TestEqual(TEXT("leveled to three"), Database.GetRowByName(Row).GetItems().Num(), 3);
			}
		});

		It(TEXT("levels unequal owners to within one entry"), [this]()
		{
			const TArray<AActor*> Owners = { Fixture->Owner, Fixture->SpawnSecondOwner(), Fixture->SpawnSecondOwner() };
			const int32 NumToLog[] = { 5, 5, 4 };
			for (int32 Index = 0; Index < 5; ++Index)
			{
				for (int32 OwnerIndex = 0; OwnerIndex < Owners.Num(); ++OwnerIndex)
				{
					if (Index < NumToLog[OwnerIndex])
					{
						++Fixture->Clock;
						UE_VLOG(Owners[OwnerIndex], LogVisualLoggerScriptingTest, Log, TEXT("line"));
					}
				}
			}
			TArray<FName> Rows;
			for (AActor* Actor : Owners)
			{
				Rows.Add(ULogVisualizerSubsystem::GetOwnerName(Actor));
			}

			// 14 entries against a cap of 12 trim to 10: the rows of five come down to the row of four, then share the rest one each
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true, /*MaxEntries*/ 12);
			FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();
			TestEqual(TEXT("first row of five"), Database.GetRowByName(Rows[0]).GetItems().Num(), 3);
			TestEqual(TEXT("second row of five"), Database.GetRowByName(Rows[1]).GetItems().Num(), 3);
			TestEqual(TEXT("row of four untouched"), Database.GetRowByName(Rows[2]).GetItems().Num(), 4);
		});

		It(TEXT("raises for a cap below one"), [this]()
		{
			TestTrue(TEXT("raised"), CaptureRaise([]() { ULogVisualizerSubsystem::SetDataCaptureEnabled(true, 0); }).Contains(TEXT("MaxEntries")));
		});

		It(TEXT("delivers two entries for two flushes in one tick"), [this]()
		{
			Fixture->Log(TEXT("first"));
			UVisualLoggerRecordingLibrary::FlushRecording();
			UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("second at the same stamp"));
			UVisualLoggerRecordingLibrary::FlushRecording();
			const TArray<FVisualLoggerOwnerInfo> Owners = ULogVisualizerSubsystem::GetOwners();
			if (!TestEqual(TEXT("one owner"), Owners.Num(), 1))
			{
				return;
			}
			TestEqual(TEXT("two entries"), Owners[0].NumEntries, 2);
			TestEqual(TEXT("same stamp"), Owners[0].FirstTimeStamp, Owners[0].LastTimeStamp);
		});
	});

	Describe(TEXT("Pause"), [this]()
	{
		It(TEXT("holds entries while paused and delivers them on resume"), [this]()
		{
			Fixture->Log();
			ULogVisualizerSubsystem::SetPaused(true);
			TestTrue(TEXT("paused"), ULogVisualizerSubsystem::IsPaused());
			Fixture->Log();
			Fixture->Log();
			TestEqual(TEXT("logged before the pause is delivered, logged during it is held"), Fixture->NumOwnerEntries(), 1);
			ULogVisualizerSubsystem::SetPaused(false);
			TestFalse(TEXT("resumed"), ULogVisualizerSubsystem::IsPaused());
			TestEqual(TEXT("delivered"), Fixture->NumOwnerEntries(), 3);
		});

		It(TEXT("resumes and clears players-only when recording stops"), [this]()
		{
			GetMutableDefault<ULogVisualizerSettings>()->bUsePlayersOnlyForPause = true;
			ULogVisualizerSubsystem::SetPaused(true);
			TestTrue(TEXT("players only pending"), Fixture->World->bPlayersOnlyPending);
			FVisualLogger::Get().SetIsRecording(false);
			TestFalse(TEXT("not paused"), ULogVisualizerSubsystem::IsPaused());
			TestFalse(TEXT("players only cleared"), Fixture->World->bPlayersOnlyPending);
		});

		It(TEXT("raises when pausing while not recording"), [this]()
		{
			FVisualLogger::Get().SetIsRecording(false);
			TestTrue(TEXT("raised"), CaptureRaise([]() { ULogVisualizerSubsystem::SetPaused(true); }).Contains(TEXT("not recording")));
			TestFalse(TEXT("still not paused"), ULogVisualizerSubsystem::IsPaused());
			TestTrue(TEXT("resume is fine"), CaptureRaise([]() { ULogVisualizerSubsystem::SetPaused(false); }).IsEmpty());
		});

		It(TEXT("ending capture while paused drops the held entries and resumes"), [this]()
		{
			Fixture->Log();
			ULogVisualizerSubsystem::SetPaused(true);
			Fixture->Log();
			Fixture->Log();
			ULogVisualizerSubsystem::SetDataCaptureEnabled(false);
			TestFalse(TEXT("resumed"), ULogVisualizerSubsystem::IsPaused());
			TestEqual(TEXT("only what preceded the pause remains"), Fixture->NumOwnerEntries(), 1);
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true);
			Fixture->Log();
			TestEqual(TEXT("the paused tail is gone for good"), Fixture->NumOwnerEntries(), 2);
		});

		It(TEXT("leaves a players-only state it did not set alone on resume"), [this]()
		{
			GetMutableDefault<ULogVisualizerSettings>()->bUsePlayersOnlyForPause = true;
			Fixture->World->bPlayersOnlyPending = true;
			ULogVisualizerSubsystem::SetPaused(false);
			TestTrue(TEXT("players-only kept"), Fixture->World->bPlayersOnlyPending);
			Fixture->World->bPlayersOnlyPending = false;
		});
	});

	Describe(TEXT("SaveToFile"), [this]()
	{
		It(TEXT("saves every owner, or one by name, under Saved"), [this]()
		{
			Fixture->Log();
			Fixture->Log();
			AActor* Other = Fixture->World->SpawnActor<AActor>();
			++Fixture->Clock;
			UE_VLOG(Other, LogVisualLoggerScriptingTest, Log, TEXT("other"));

			const FVisualLoggerSaveResult All = ULogVisualizerSubsystem::SaveToFile(Fixture->FilePath(TEXT("all.bvlog")), TOptional<TArray<FName>>());
			TestEqual(TEXT("two owners"), All.NumOwners, 2);
			TestEqual(TEXT("three entries"), All.NumEntries, 3);
			TestTrue(TEXT("written"), FPaths::FileExists(All.FilePath));
			TestFalse(TEXT("absolute"), FPaths::IsRelative(All.FilePath));

			const FName OwnerRow = ULogVisualizerSubsystem::GetOwnerName(Fixture->Owner);
			const FVisualLoggerSaveResult One = ULogVisualizerSubsystem::SaveToFile(Fixture->FilePath(TEXT("one.bvlog")), TArray<FName>{ OwnerRow });
			TestEqual(TEXT("one owner"), One.NumOwners, 1);
			TestEqual(TEXT("two entries"), One.NumEntries, 2);
			TestTrue(TEXT("written"), FPaths::FileExists(One.FilePath));

			// a relative path resolves against the executable directory, as FPaths::ConvertRelativePathToFull does
			const FString Relative = FPaths::ProjectSavedDir() / TEXT("Automation/VisualLogger/relative.bvlog");
			const FVisualLoggerSaveResult FromRelative = ULogVisualizerSubsystem::SaveToFile(Relative, TOptional<TArray<FName>>());
			TestEqual(TEXT("canonical"), FromRelative.FilePath, Fixture->FilePath(TEXT("relative.bvlog")));
		});

		It(TEXT("raises when there is no data"), [this]()
		{
			const FString Path = Fixture->FilePath(TEXT("nodata.bvlog"));
			TestTrue(TEXT("raised")
				, CaptureRaise([&Path]() { ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>()); })
					.Contains(TEXT("no recorded data")));
			TestFalse(TEXT("nothing written"), FPaths::FileExists(Path));
		});

		It(TEXT("raises for an unknown owner, listing the known ones"), [this]()
		{
			Fixture->Log();
			const FString Path = Fixture->FilePath(TEXT("unknown.bvlog"));
			const FString Raised = CaptureRaise([&Path]() { ULogVisualizerSubsystem::SaveToFile(Path, TArray<FName>{ TEXT("Nobody") }); });
			TestTrue(TEXT("names the owner"), Raised.Contains(TEXT("Nobody")));
			TestTrue(TEXT("lists the known"), Raised.Contains(ULogVisualizerSubsystem::GetOwnerName(Fixture->Owner).ToString()));
			TestFalse(TEXT("nothing written"), FPaths::FileExists(Path));
		});

		It(TEXT("raises for a path outside Saved, including one escaping through .."), [this]()
		{
			Fixture->Log();
			const FString Outside = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("outside.bvlog"));
			TestTrue(TEXT("raised outside")
				, CaptureRaise([&Outside]() { ULogVisualizerSubsystem::SaveToFile(Outside, TOptional<TArray<FName>>()); }).Contains(TEXT("outside")));
			TestFalse(TEXT("nothing written"), FPaths::FileExists(Outside));

			const FString Escaping = Fixture->FileDirectory() / TEXT("../../../escaped.bvlog");
			TestTrue(TEXT("raised escaping")
				, CaptureRaise([&Escaping]() { ULogVisualizerSubsystem::SaveToFile(Escaping, TOptional<TArray<FName>>()); })
					.Contains(TEXT("outside")));
			TestFalse(TEXT("nothing written"), FPaths::FileExists(FPaths::ConvertRelativePathToFull(Escaping)));
		});

		It(TEXT("raises for a wrong extension"), [this]()
		{
			Fixture->Log();
			const FString Path = Fixture->FilePath(TEXT("wrong.ini"));
			TestTrue(TEXT("raised")
				, CaptureRaise([&Path]() { ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>()); }).Contains(TEXT("extension")));
			TestFalse(TEXT("nothing written"), FPaths::FileExists(Path));
		});

		It(TEXT("overwrites only with bOverwrite and only a Visual Logger file"), [this]()
		{
			Fixture->Log();
			const FString Path = Fixture->FilePath(TEXT("existing.bvlog"));
			ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>());
			const int64 SizeBefore = FileSize(Path);
			TestTrue(TEXT("raised without overwrite")
				, CaptureRaise([&Path]() { ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>()); }).Contains(TEXT("bOverwrite")));

			Fixture->Log();
			TestTrue(TEXT("overwritten")
				, CaptureRaise([&Path]() { ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>(), /*bOverwrite*/ true); }).IsEmpty());
			TestTrue(TEXT("grew"), FileSize(Path) > SizeBefore);

			// a target that exists but cannot be written
			FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, true);
			const FString ReadOnlyRaise = CaptureRaise([&Path]()
			{
				ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>(), /*bOverwrite*/ true);
			});
			FPlatformFileManager::Get().GetPlatformFile().SetReadOnly(*Path, false);
			TestTrue(TEXT("raised for a read-only target"), ReadOnlyRaise.Contains(TEXT("could not be created or written")));

			const FString Foreign = Fixture->FilePath(TEXT("foreign.bvlog"));
			FFileHelper::SaveStringToFile(TEXT("[Section]\nKey=Value\n"), *Foreign);
			const int64 ForeignSize = FileSize(Foreign);
			TestTrue(TEXT("raised for a foreign file")
				, CaptureRaise([&Foreign]()
				{
					ULogVisualizerSubsystem::SaveToFile(Foreign, TOptional<TArray<FName>>(), /*bOverwrite*/ true);
				}).Contains(TEXT("not a Visual Logger file")));
			TestEqual(TEXT("untouched"), FileSize(Foreign), ForeignSize);
		});
	});

	Describe(TEXT("LoadFromFile"), [this]()
	{
		It(TEXT("loads a saved file back with matching counts"), [this]()
		{
			Fixture->Log();
			Fixture->Log();
			const FString Path = Fixture->FilePath(TEXT("roundtrip.bvlog"));
			const FName OwnerRow = ULogVisualizerSubsystem::GetOwnerName(Fixture->Owner);
			ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>());
			ULogVisualizerSubsystem::ClearData();
			TestEqual(TEXT("cleared"), ULogVisualizerSubsystem::GetOwners().Num(), 0);

			const FVisualLoggerLoadResult Result = ULogVisualizerSubsystem::LoadFromFile(Path);
			TestEqual(TEXT("one owner loaded"), Result.NumOwnersLoaded, 1);
			TestEqual(TEXT("two entries loaded"), Result.NumEntriesLoaded, 2);
			TestFalse(TEXT("complete"), Result.bPartial);
			TestEqual(TEXT("latest version"), Result.FileVersion, static_cast<int32>(EVisualLoggerVersion::LatestVersion));
			TestEqual(TEXT("canonical path"), Result.FilePath, Path);

			const TArray<FVisualLoggerOwnerInfo> Owners = ULogVisualizerSubsystem::GetOwners();
			if (!TestEqual(TEXT("row back"), Owners.Num(), 1))
			{
				return;
			}
			TestEqual(TEXT("row name kept"), Owners[0].OwnerName, OwnerRow);
			TestEqual(TEXT("entries back"), Owners[0].NumEntries, 2);
			TestEqual(TEXT("stamps kept"), Owners[0].LastTimeStamp, 2.0);

			// a second load appends; the counts are the file's
			const FVisualLoggerLoadResult Again = ULogVisualizerSubsystem::LoadFromFile(Path);
			TestEqual(TEXT("file counts"), Again.NumEntriesLoaded, 2);
			TestEqual(TEXT("appended"), ULogVisualizerSubsystem::GetOwners()[0].NumEntries, 4);
		});

		It(TEXT("capture cap applies after a script load"), [this]()
		{
			for (int32 Index = 0; Index < 15; ++Index)
			{
				Fixture->Log();
			}
			const FString Path = Fixture->FilePath(TEXT("overcap.bvlog"));
			const FName OwnerRow = Fixture->OwnerRow();
			ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>());
			ULogVisualizerSubsystem::ClearData();

			// the fixture's teardown turns capture off and restores it with the default cap
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true, /*MaxEntries*/ 10);
			const FVisualLoggerLoadResult Result = ULogVisualizerSubsystem::LoadFromFile(Path);
			TestEqual(TEXT("the file's count"), Result.NumEntriesLoaded, 15);
			// the database is read directly: a subsystem reader drains the intake, which trims the store itself
			if (!TestTrue(TEXT("the owner's row exists"), FVisualLoggerDatabase::Get().ContainsRowByName(OwnerRow)))
			{
				return;
			}
			const TArray<FVisualLogDevice::FVisualLogEntryItem>& Items = FVisualLoggerDatabase::Get().GetRowByName(OwnerRow).GetItems();
			if (TestEqual(TEXT("trimmed to 90% of the cap by the load"), Items.Num(), 9))
			{
				TestEqual(TEXT("newest kept"), Items.Last().Entry.TimeStamp, 15.0);
			}
		});

		It(TEXT("a script load lands while paused"), [this]()
		{
			Fixture->Log();
			Fixture->Log();
			const FString Path = Fixture->FilePath(TEXT("paused.bvlog"));
			const FName OwnerRow = Fixture->OwnerRow();
			ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>());
			ULogVisualizerSubsystem::ClearData();

			// the fixture's teardown stops recording, which ends the pause
			ULogVisualizerSubsystem::SetPaused(true);
			if (!TestTrue(TEXT("paused"), ULogVisualizerSubsystem::IsPaused()))
			{
				return;
			}
			const FVisualLoggerLoadResult Result = ULogVisualizerSubsystem::LoadFromFile(Path);
			TestEqual(TEXT("two entries loaded"), Result.NumEntriesLoaded, 2);
			TestEqual(TEXT("visible before resume"), FRecordingFixture::InfoOf(OwnerRow).NumEntries, 2);
			ULogVisualizerSubsystem::SetPaused(false);
			TestEqual(TEXT("unchanged by resume"), FRecordingFixture::InfoOf(OwnerRow).NumEntries, 2);
		});

		It(TEXT("reports a damaged file as partial and returns"), [this]()
		{
			Fixture->Log();
			Fixture->Log();
			const FString Path = Fixture->FilePath(TEXT("whole.bvlog"));
			ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>());
			const int64 Size = FileSize(Path);

			// the file twice over is two frames; the cut lands inside the second, whose entries are dropped
			TArray<uint8> TwoFrames;
			FFileHelper::LoadFileToArray(TwoFrames, *Path);
			TwoFrames.Append(TArray<uint8>(TwoFrames));
			TwoFrames.SetNum(TwoFrames.Num() - 12);
			const FString Truncated = Fixture->FilePath(TEXT("truncated.bvlog"));
			FFileHelper::SaveArrayToFile(TwoFrames, *Truncated);
			ULogVisualizerSubsystem::ClearData();
			const FVisualLoggerLoadResult TruncatedResult = ULogVisualizerSubsystem::LoadFromFile(Truncated);
			TestTrue(TEXT("truncated mid-frame is partial"), TruncatedResult.bPartial);
			TestEqual(TEXT("truncated mid-frame keeps the whole frame only"), TruncatedResult.NumEntriesLoaded, 2);

			// 1 to 3 bytes fail the next tag read, 4 are a tag that is not a frame tag, 5 and more leave bytes unread
			for (int64 Extra = 1; Extra <= 5; ++Extra)
			{
				const FString Padded = CopyResized(Path, *FString::Printf(TEXT("padded%lld.bvlog"), Extra), Size + Extra);
				ULogVisualizerSubsystem::ClearData();
				const FVisualLoggerLoadResult Result = ULogVisualizerSubsystem::LoadFromFile(Padded);
				TestTrue(*FString::Printf(TEXT("%lld trailing bytes is partial"), Extra), Result.bPartial);
				TestEqual(*FString::Printf(TEXT("%lld trailing bytes keeps the frame"), Extra), Result.NumEntriesLoaded, 2);
			}

			// a second frame in the old format cut inside its version field
			TArray<uint8> Bytes;
			FFileHelper::LoadFileToArray(Bytes, *Path);
			FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
			Writer.Seek(Bytes.Num());
			int32 OldTag = OldCustomVersionFrameTag;
			uint8 HalfVersion[2] = { 0, 0 };
			Writer << OldTag;
			Writer.Serialize(HalfVersion, sizeof(HalfVersion));
			const FString CutVersion = Fixture->FilePath(TEXT("cutversion.bvlog"));
			FFileHelper::SaveArrayToFile(Bytes, *CutVersion);
			ULogVisualizerSubsystem::ClearData();
			const FVisualLoggerLoadResult CutResult = ULogVisualizerSubsystem::LoadFromFile(CutVersion);
			TestTrue(TEXT("cut version field is partial"), CutResult.bPartial);
			TestEqual(TEXT("cut version field keeps the first frame"), CutResult.NumEntriesLoaded, 2);
		});

		It(TEXT("refuses a file over the caller's size limit"), [this]()
		{
			Fixture->Log();
			const FString Path = Fixture->FilePath(TEXT("capped.bvlog"));
			ULogVisualizerSubsystem::SaveToFile(Path, TOptional<TArray<FName>>());
			const TValueOrError<UE::LogVisualizer::Private::FLogVisualizerLoadOutcome, FString> Refused
				= UE::LogVisualizer::Private::FLogVisualizerStore::Get().LoadFromFileBypassingPause(Path, /*MaxFileSize*/ 8);
			TestTrue(TEXT("refused"), Refused.HasError() && Refused.GetError().Contains(TEXT("files over 8 bytes")));
			TestTrue(TEXT("no limit loads it"), UE::LogVisualizer::Private::FLogVisualizerStore::Get().LoadFromFile(Path).HasValue());
		});

		It(TEXT("raises for a well-formed file with no entries"), [this]()
		{
			TArray<uint8> Bytes;
			FMemoryWriter Writer(Bytes, /*bIsPersistent*/ true);
			TArray<FVisualLogDevice::FVisualLogEntryItem> NoItems;
			FVisualLoggerHelpers::Serialize(Writer, NoItems);
			const FString Empty = Fixture->FilePath(TEXT("noentries.bvlog"));
			FFileHelper::SaveArrayToFile(Bytes, *Empty);
			TestTrue(TEXT("raised"), CaptureRaise([&Empty]() { ULogVisualizerSubsystem::LoadFromFile(Empty); }).Contains(TEXT("holds no entries")));
		});

		// the raise names the problem and the store stays empty
		const auto TestLoadRaises = [this](const FString& Path, const TCHAR* Expected)
		{
			TestTrue(TEXT("raised"), CaptureRaise([&Path]() { ULogVisualizerSubsystem::LoadFromFile(Path); }).Contains(Expected));
			TestEqual(TEXT("nothing loaded"), ULogVisualizerSubsystem::GetOwners().Num(), 0);
		};

		It(TEXT("raises for a missing file"), [this, TestLoadRaises]()
		{
			TestLoadRaises(Fixture->FilePath(TEXT("missing.bvlog")), TEXT("does not exist"));
		});

		It(TEXT("raises for a path outside Saved and Logs"), [TestLoadRaises]()
		{
			TestLoadRaises(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("outside.bvlog")), TEXT("outside"));
		});

		It(TEXT("raises for a foreign file"), [this, TestLoadRaises]()
		{
			const FString Foreign = Fixture->FilePath(TEXT("foreign.bvlog"));
			FFileHelper::SaveStringToFile(TEXT("[Section]\nKey=Value\n"), *Foreign);
			TestLoadRaises(Foreign, TEXT("not a Visual Logger file"));
		});

		It(TEXT("raises for a malformed version rather than reporting no entries"), [this, TestLoadRaises]()
		{
			// the old frame tag followed by a negative version
			TArray<uint8> Bytes;
			FMemoryWriter Writer(Bytes);
			int32 OldTag = OldCustomVersionFrameTag;
			int32 Version = -1;
			Writer << OldTag << Version;
			TestTrue(TEXT("old tag recognized"), FVisualLoggerHelpers::IsOldCustomVersionFrameTag(OldTag));
			const FString Malformed = Fixture->FilePath(TEXT("malformed.bvlog"));
			FFileHelper::SaveArrayToFile(Bytes, *Malformed);
			TestLoadRaises(Malformed, TEXT("malformed version"));
		});

		It(TEXT("raises for an empty file"), [this, TestLoadRaises]()
		{
			const FString Empty = Fixture->FilePath(TEXT("empty.bvlog"));
			FFileHelper::SaveArrayToFile(TArray<uint8>(), *Empty);
			TestLoadRaises(Empty, TEXT("not a Visual Logger file"));
		});
	});

	Describe(TEXT("ClearData and Refresh"), [this]()
	{
		It(TEXT("clears twice without complaint"), [this]()
		{
			Fixture->Log();
			ULogVisualizerSubsystem::ClearData();
			TestEqual(TEXT("empty, the entry logged this tick included"), ULogVisualizerSubsystem::GetOwners().Num(), 0);
			TestTrue(TEXT("second clear is fine"), CaptureRaise([]() { ULogVisualizerSubsystem::ClearData(); }).IsEmpty());
			Fixture->Log();
			TestEqual(TEXT("records again"), ULogVisualizerSubsystem::GetOwners().Num(), 1);
		});

		It(TEXT("refreshes while recording and raises otherwise"), [this]()
		{
			Fixture->Log();
			TestTrue(TEXT("refresh is fine"), CaptureRaise([]() { ULogVisualizerSubsystem::Refresh(); }).IsEmpty());
			TestEqual(TEXT("delivered"), FVisualLoggerDatabase::Get().NumberOfRows(), 1);
			ULogVisualizerSubsystem::SetDataCaptureEnabled(false);
			TestTrue(TEXT("raised without a client")
				, CaptureRaise([]() { ULogVisualizerSubsystem::Refresh(); }).Contains(TEXT("nothing captures")));
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true);
			FVisualLogger::Get().SetIsRecording(false);
			TestTrue(TEXT("raised"), CaptureRaise([]() { ULogVisualizerSubsystem::Refresh(); }).Contains(TEXT("not recording")));
		});

		It(TEXT("readers deliver the last tick after recording stops"), [this]()
		{
			Fixture->Log();
			FVisualLogger::Get().SetIsRecording(false);
			TestEqual(TEXT("entry of the stopping tick listed"), Fixture->NumOwnerEntries(), 1);
		});
	});

	Describe(TEXT("GetOwnerName"), [this]()
	{
		It(TEXT("returns the row name of a logging actor"), [this]()
		{
			Fixture->Log();
			const FName Row = ULogVisualizerSubsystem::GetOwnerName(Fixture->Owner);
			TestEqual(TEXT("matches the row"), Row, ULogVisualizerSubsystem::GetOwners()[0].OwnerName);
			TestTrue(TEXT("carries the full name"), Row.ToString().Contains(Fixture->Owner->GetName()));
		});

		It(TEXT("raises for null, a never-logged object and an owner whose data was cleared"), [this]()
		{
			TestTrue(TEXT("null"), CaptureRaise([]() { ULogVisualizerSubsystem::GetOwnerName(nullptr); }).Contains(TEXT("null")));
			AActor* Silent = Fixture->World->SpawnActor<AActor>();
			TestTrue(TEXT("never logged")
				, CaptureRaise([Silent]() { ULogVisualizerSubsystem::GetOwnerName(Silent); }).Contains(TEXT("never logged")));

			Fixture->Log();
			ULogVisualizerSubsystem::ClearData();
			TestTrue(TEXT("no row"), CaptureRaise([this]() { ULogVisualizerSubsystem::GetOwnerName(Fixture->Owner); }).Contains(TEXT("no row")));
		});

		It(TEXT("raises once the owner's world ended while the row survives"), [this]()
		{
			Fixture->Log();
			ULogVisualizerSubsystem::Refresh();
			const FName Row = ULogVisualizerSubsystem::GetOwnerName(Fixture->Owner);
			// what UWorld::CleanupWorld does: the recorder drops the world's owners and their names
			FVisualLogger::Get().Cleanup(Fixture->World);
			TestTrue(TEXT("names cleared")
				, CaptureRaise([this]() { ULogVisualizerSubsystem::GetOwnerName(Fixture->Owner); }).Contains(TEXT("names were cleared")));
			const TArray<FVisualLoggerOwnerInfo> Owners = ULogVisualizerSubsystem::GetOwners();
			TestTrue(TEXT("row still listed"), Owners.Num() == 1 && Owners[0].OwnerName == Row);
		});
	});

	Describe(TEXT("GetEntries"), [this]()
	{
		It(TEXT("returns lines, shapes, events, nested status, histogram samples and packed mesh points"), [this]()
		{
			++Fixture->Clock;
			UE_VLOG_UELOGF(Fixture->Owner, LogVisualLoggerScriptingTest, Log, "%ls", TEXT("text"));
			const FVector A(0, 0, 0);
			const FVector B(10, 0, 0);
			const FVector C(0, 10, 0);
			UE_VLOG_SEGMENT(Fixture->Owner, LogNavigation, Log, A, B, FColor::Red, TEXT("segment"));
			UE_VLOG_EVENTS(Fixture->Owner, FName(TEXT("TagA")), FVisualLogEventBase(TEXT("Hit"), TEXT("something hit"), ELogVerbosity::Log));
			UE_VLOG_HISTOGRAM(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("Speed"), TEXT("Forward"), FVector2D(1.0, 2.0));
			UE_VLOG_MESH(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TArray<FVector>({ A, B, C }), TArray<int32>({ 0, 1, 2 }), FColor::Blue
				, TEXT("mesh"));

			const TArray<FVisualLoggerRecordedEntry> Entries = Fixture->AllEntries();
			if (!TestEqual(TEXT("one entry"), Entries.Num(), 1))
			{
				return;
			}
			const FVisualLoggerEntryInfo& Entry = Entries[0].Entry;
			TestEqual(TEXT("owner"), Entries[0].OwnerName, Fixture->OwnerRow());
			TestEqual(TEXT("index"), Entries[0].EntryIndex, 0);
			TestTrue(TEXT("visible"), Entries[0].bVisibleInWindow);
			TestEqual(TEXT("stamp"), Entry.TimeStamp, static_cast<double>(Fixture->Clock));
			TestTrue(TEXT("location valid for an actor"), Entry.bLocationValid);

			TestEqual(TEXT("one line"), Entry.LogLines.Num(), 1);
			if (Entry.LogLines.Num() == 1)
			{
				TestEqual(TEXT("line text"), Entry.LogLines[0].Line, FString(TEXT("text")));
				TestEqual(TEXT("line category"), Entry.LogLines[0].Category, FRecordingFixture::CategoryName());
				TestEqual(TEXT("line verbosity"), Entry.LogLines[0].Verbosity, EVisualLoggerVerbosity::Log);
			}

			TestEqual(TEXT("two shapes"), Entry.Shapes.Num(), 2);
			const FVisualLoggerShapeInfo* Segment = Entry.Shapes.FindByPredicate([](const FVisualLoggerShapeInfo& Shape)
			{
				return Shape.Type == EVisualLoggerShapeType::Segment;
			});
			const FVisualLoggerShapeInfo* Mesh = Entry.Shapes.FindByPredicate([](const FVisualLoggerShapeInfo& Shape)
			{
				return Shape.Type == EVisualLoggerShapeType::Mesh;
			});
			if (TestNotNull(TEXT("segment"), Segment))
			{
				TestEqual(TEXT("segment keeps its own category"), Segment->Category, LogNavigation.GetCategoryName());
				TestEqual(TEXT("segment points"), Segment->Points, TArray<FVector>({ A, B }));
				TestEqual(TEXT("segment description"), Segment->Description, FString(TEXT("segment")));
			}
			if (TestNotNull(TEXT("mesh"), Mesh))
			{
				// (vertex count, face count, 0), the vertices, then the index triple as a vector
				TestEqual(TEXT("mesh points"), Mesh->Points, TArray<FVector>({ FVector(3, 1, 0), A, B, C, FVector(0, 1, 2) }));
			}

			TestEqual(TEXT("one event"), Entry.Events.Num(), 1);
			if (Entry.Events.Num() == 1)
			{
				TestEqual(TEXT("event name"), Entry.Events[0].Name, FString(TEXT("Hit")));
				TestEqual(TEXT("event counter"), Entry.Events[0].Counter, 1);
				TestEqual(TEXT("event tag"), Entry.Events[0].Tags.FindRef(FName(TEXT("TagA"))), 1);
			}

			const FVisualLoggerStatusEntry* Inner = Entry.Status.FindByPredicate([](const FVisualLoggerStatusEntry& Status)
			{
				return Status.Key == TEXT("InnerKey");
			});
			if (TestNotNull(TEXT("nested status"), Inner))
			{
				TestEqual(TEXT("nested path"), Inner->CategoryPath, FString(TEXT("Outer/Inner")));
				TestEqual(TEXT("nested value"), Inner->Value, FString(TEXT("InnerValue")));
			}
			const FVisualLoggerStatusEntry* OuterKey = Entry.Status.FindByPredicate([](const FVisualLoggerStatusEntry& Status)
			{
				return Status.Key == TEXT("OuterKey");
			});
			if (TestNotNull(TEXT("outer status"), OuterKey))
			{
				TestEqual(TEXT("outer path"), OuterKey->CategoryPath, FString(TEXT("Outer")));
			}

			TestEqual(TEXT("one sample"), Entry.Histograms.Num(), 1);
			if (Entry.Histograms.Num() == 1)
			{
				TestEqual(TEXT("graph"), Entry.Histograms[0].GraphName, FName(TEXT("Speed")));
				TestEqual(TEXT("series"), Entry.Histograms[0].DataName, FName(TEXT("Forward")));
				TestEqual(TEXT("sample"), Entry.Histograms[0].Sample, FVector2D(1.0, 2.0));
			}
		});

		It(TEXT("keeps the time range inclusive"), [this]()
		{
			Fixture->Log(TEXT("one"));
			Fixture->Log(TEXT("two"));
			Fixture->Log(TEXT("three"));
			const FName Row = Fixture->OwnerRow();
			const FVisualLoggerEntriesResult Middle = ULogVisualizerSubsystem::GetEntries(Row, 2.0, 2.0, FVisualLoggerEntryQuery());
			TestEqual(TEXT("exact bounds included"), Middle.Entries.Num(), 1);
			TestFalse(TEXT("not truncated"), Middle.bTruncated);
			const FVisualLoggerEntriesResult Tail = ULogVisualizerSubsystem::GetEntries(Row, 2.5, 100.0, FVisualLoggerEntryQuery());
			TestEqual(TEXT("one after 2.5"), Tail.Entries.Num(), 1);
			TestEqual(TEXT("in arrival order"), Tail.Entries.Num() == 1 ? Tail.Entries[0].EntryIndex : -1, 2);
			TestEqual(TEXT("none outside"), ULogVisualizerSubsystem::GetEntries(Row, 10.0, 20.0, FVisualLoggerEntryQuery()).Entries.Num(), 0);
			TestTrue(TEXT("inverted range raises")
				, CaptureRaise([Row]() { ULogVisualizerSubsystem::GetEntries(Row, 3.0, 2.0, FVisualLoggerEntryQuery()); })
					.Contains(TEXT("after EndTime")));
		});

		It(TEXT("selects by category per line and per shape"), [this]()
		{
			++Fixture->Clock;
			UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("line"));
			UE_VLOG_SEGMENT(Fixture->Owner, LogNavigation, Log, FVector::ZeroVector, FVector(1, 0, 0), FColor::Red, TEXT("segment"));
			const FName Row = Fixture->OwnerRow();

			FVisualLoggerEntryQuery ShapeOnly;
			ShapeOnly.Categories = { LogNavigation.GetCategoryName() };
			const TArray<FVisualLoggerRecordedEntry> ByShape = ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, ShapeOnly).Entries;
			if (TestEqual(TEXT("entry kept for its shape"), ByShape.Num(), 1))
			{
				TestEqual(TEXT("line dropped"), ByShape[0].Entry.LogLines.Num(), 0);
				TestEqual(TEXT("shape kept"), ByShape[0].Entry.Shapes.Num(), 1);
			}

			FVisualLoggerEntryQuery LineOnly;
			LineOnly.Categories = { FRecordingFixture::CategoryName() };
			const TArray<FVisualLoggerRecordedEntry> ByLine = ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, LineOnly).Entries;
			if (TestEqual(TEXT("entry kept for its line"), ByLine.Num(), 1))
			{
				TestEqual(TEXT("line kept"), ByLine[0].Entry.LogLines.Num(), 1);
				TestEqual(TEXT("shape dropped"), ByLine[0].Entry.Shapes.Num(), 0);
			}

			FVisualLoggerEntryQuery Nothing;
			Nothing.Categories = { FName(TEXT("NoSuchCategory")) };
			TestEqual(TEXT("entry with nothing matching is left out"), ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, Nothing).Entries.Num()
				, 0);

			FVisualLoggerEntryQuery NoShapes;
			NoShapes.bIncludeShapes = false;
			const TArray<FVisualLoggerRecordedEntry> WithoutShapes = ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, NoShapes).Entries;
			TestEqual(TEXT("shapes excluded"), WithoutShapes.Num() == 1 ? WithoutShapes[0].Entry.Shapes.Num() : -1, 0);
		});

		It(TEXT("selects events by name and leaves out status and histograms on request"), [this]()
		{
			++Fixture->Clock;
			UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("line"));
			UE_VLOG_EVENTS(Fixture->Owner, FName(TEXT("TagA")), FVisualLogEventBase(TEXT("Hit"), TEXT(""), ELogVerbosity::Log));
			UE_VLOG_HISTOGRAM(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("Speed"), TEXT("Forward"), FVector2D(1.0, 2.0));
			const FName Row = Fixture->OwnerRow();

			FVisualLoggerEntryQuery EventOnly;
			EventOnly.Categories = { FName(TEXT("Hit")) };
			const TArray<FVisualLoggerRecordedEntry> ByEvent = ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, EventOnly).Entries;
			if (TestEqual(TEXT("entry kept for its event"), ByEvent.Num(), 1))
			{
				TestEqual(TEXT("event kept"), ByEvent[0].Entry.Events.Num(), 1);
				TestEqual(TEXT("line dropped"), ByEvent[0].Entry.LogLines.Num(), 0);
				TestEqual(TEXT("sample dropped"), ByEvent[0].Entry.Histograms.Num(), 0);
			}

			FVisualLoggerEntryQuery Lean;
			Lean.bIncludeStatus = false;
			Lean.bIncludeHistograms = false;
			const TArray<FVisualLoggerRecordedEntry> Stripped = ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, Lean).Entries;
			if (TestEqual(TEXT("entry kept"), Stripped.Num(), 1))
			{
				TestEqual(TEXT("status left out"), Stripped[0].Entry.Status.Num(), 0);
				TestEqual(TEXT("histograms left out"), Stripped[0].Entry.Histograms.Num(), 0);
				TestEqual(TEXT("line kept"), Stripped[0].Entry.LogLines.Num(), 1);
			}
			const TArray<FVisualLoggerRecordedEntry> Full = Fixture->AllEntries();
			TestTrue(TEXT("status present by default"), Full.Num() == 1 && Full[0].Entry.Status.Num() > 0);
			TestTrue(TEXT("histograms present by default"), Full.Num() == 1 && Full[0].Entry.Histograms.Num() > 0);
		});

		It(TEXT("caps the entries and the search hits at 10000 and says so"), [this]()
		{
			for (int32 Index = 0; Index < 10001; ++Index)
			{
				Fixture->Log();
			}
			const FVisualLoggerEntriesResult All = ULogVisualizerSubsystem::GetEntries(Fixture->OwnerRow(), 0.0, 20000.0, FVisualLoggerEntryQuery());
			TestEqual(TEXT("entries capped"), All.Entries.Num(), 10000);
			TestTrue(TEXT("entries flagged"), All.bTruncated);
			const FVisualLoggerEntriesResult Some = ULogVisualizerSubsystem::GetEntries(Fixture->OwnerRow(), 0.0, 10.0, FVisualLoggerEntryQuery());
			TestEqual(TEXT("narrower range fits"), Some.Entries.Num(), 10);
			TestFalse(TEXT("narrower range not flagged"), Some.bTruncated);
			const FVisualLoggerSearchResult Hits = ULogVisualizerSubsystem::SearchLogText(TEXT("line"), false);
			TestEqual(TEXT("hits capped"), Hits.Hits.Num(), 10000);
			TestTrue(TEXT("hits flagged"), Hits.bTruncated);
		});

		It(TEXT("applies the category filters when asked"), [this]()
		{
			Fixture->Log();
			const FName Row = Fixture->OwnerRow();
			FVisualLoggerEntryQuery Filtered;
			Filtered.bApplyCategoryFilters = true;
			TestEqual(TEXT("enabled category passes"), ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, Filtered).Entries.Num(), 1);

			FVisualLoggerFilters::Get().GetCategoryByName(FRecordingFixture::CategoryName()).Enabled = 0;
			// the owner's snapshot adds status to every entry; status alone does not keep it
			TestEqual(TEXT("disabled category drops the status-only entry")
				, ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, Filtered).Entries.Num(), 0);
			TestEqual(TEXT("filters ignored by default")
				, ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, FVisualLoggerEntryQuery()).Entries.Num(), 1);

			FVisualLoggerFilters::Get().GetCategoryByName(FRecordingFixture::CategoryName()).Enabled = 1;
			FVisualLoggerFilters::Get().GetCategoryByName(FRecordingFixture::CategoryName()).LogVerbosity = ELogVerbosity::Warning;
			TestEqual(TEXT("verbosity cap drops a Log line"), ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, Filtered).Entries.Num(), 0);
		});

		It(TEXT("a data block alone keeps its entry under the category filters"), [this]()
		{
			++Fixture->Clock;
			FVisualLogEntry* Entry = FVisualLogger::GetEntryToWrite(Fixture->Owner, LogVisualLoggerScriptingTest);
			if (!TestNotNull(TEXT("entry to write"), Entry))
			{
				return;
			}
			Entry->AddDataBlock(TEXT("Blob"), TArray<uint8>({ 1, 2, 3 }), FRecordingFixture::CategoryName(), ELogVerbosity::Log);
			const FName Row = Fixture->OwnerRow();
			FVisualLoggerEntryQuery Filtered;
			Filtered.bApplyCategoryFilters = true;
			const TArray<FVisualLoggerRecordedEntry> Kept = ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, Filtered).Entries;
			if (TestEqual(TEXT("enabled category keeps the entry"), Kept.Num(), 1))
			{
				TestEqual(TEXT("no lines"), Kept[0].Entry.LogLines.Num(), 0);
			}

			ULogVisualizerSubsystem::SetCategoryFilter(FRecordingFixture::CategoryName(), false, EVisualLoggerVerbosity::Log);
			TestEqual(TEXT("disabled category drops the entry"), ULogVisualizerSubsystem::GetEntries(Row, 0.0, 100.0, Filtered).Entries.Num(), 0);
		});

		It(TEXT("raises for an unknown owner"), [this]()
		{
			TestTrue(TEXT("raised")
				, CaptureRaise([]() { ULogVisualizerSubsystem::GetEntries(TEXT("Nobody"), 0.0, 1.0, FVisualLoggerEntryQuery()); })
					.Contains(TEXT("unknown owner")));
		});
	});

	Describe(TEXT("GetEntryAtTime"), [this]()
	{
		It(TEXT("returns the latest entry at or before the time, the later arrival on a tie"), [this]()
		{
			Fixture->Log(TEXT("one"));
			Fixture->Log(TEXT("two"));
			UVisualLoggerRecordingLibrary::FlushRecording();
			UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("two again"));
			Fixture->Log(TEXT("three"));
			const FName Row = Fixture->OwnerRow();

			TestEqual(TEXT("exact stamp"), ULogVisualizerSubsystem::GetEntryAtTime(Row, 1.0).EntryIndex, 0);
			const FVisualLoggerRecordedEntry Tie = ULogVisualizerSubsystem::GetEntryAtTime(Row, 2.0);
			TestEqual(TEXT("tie picks the later arrival"), Tie.EntryIndex, 2);
			TestEqual(TEXT("tie entry text"), Tie.Entry.LogLines.Num() == 1 ? Tie.Entry.LogLines[0].Line : FString(), FString(TEXT("two again")));
			TestEqual(TEXT("between stamps"), ULogVisualizerSubsystem::GetEntryAtTime(Row, 2.5).EntryIndex, 2);
			TestEqual(TEXT("after the last"), ULogVisualizerSubsystem::GetEntryAtTime(Row, 50.0).EntryIndex, 3);
			TestTrue(TEXT("before the first raises")
				, CaptureRaise([Row]() { ULogVisualizerSubsystem::GetEntryAtTime(Row, 0.5); }).Contains(TEXT("no entry at or before")));
			TestTrue(TEXT("unknown owner raises")
				, CaptureRaise([]() { ULogVisualizerSubsystem::GetEntryAtTime(TEXT("Nobody"), 1.0); }).Contains(TEXT("unknown owner")));
		});
	});

	Describe(TEXT("Histograms"), [this]()
	{
		It(TEXT("lists graphs and round-trips graph and series visibility"), [this]()
		{
			++Fixture->Clock;
			UE_VLOG_HISTOGRAM(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("Speed"), TEXT("Forward"), FVector2D(1.0, 2.0));
			UE_VLOG_HISTOGRAM(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("Speed"), TEXT("Side"), FVector2D(1.0, 3.0));
			const FName Row = Fixture->OwnerRow();

			TArray<FVisualLoggerHistogramGraphInfo> Graphs = ULogVisualizerSubsystem::GetHistogramGraphs(Row);
			if (!TestEqual(TEXT("one graph"), Graphs.Num(), 1))
			{
				return;
			}
			TestEqual(TEXT("graph name"), Graphs[0].GraphName, FName(TEXT("Speed")));
			TestEqual(TEXT("two series"), Graphs[0].DataNames, TArray<FName>({ TEXT("Forward"), TEXT("Side") }));
			TestTrue(TEXT("visible"), Graphs[0].bVisible);
			TestEqual(TEXT("series visible"), Graphs[0].DataVisible, TArray<bool>({ true, true }));

			ULogVisualizerSubsystem::SetHistogramGraphVisible(Row, TEXT("Speed"), false);
			ULogVisualizerSubsystem::SetHistogramDataVisible(TEXT("Speed"), TEXT("Side"), false);
			Graphs = ULogVisualizerSubsystem::GetHistogramGraphs(Row);
			if (TestEqual(TEXT("still one graph"), Graphs.Num(), 1))
			{
				TestFalse(TEXT("graph hidden"), Graphs[0].bVisible);
				TestEqual(TEXT("series hidden"), Graphs[0].DataVisible, TArray<bool>({ true, false }));
			}
			ULogVisualizerSubsystem::SetHistogramGraphVisible(Row, TEXT("Speed"), true);
			ULogVisualizerSubsystem::SetHistogramDataVisible(TEXT("Speed"), TEXT("Side"), true);
			Graphs = ULogVisualizerSubsystem::GetHistogramGraphs(Row);
			if (TestEqual(TEXT("one graph after the round trip"), Graphs.Num(), 1))
			{
				TestTrue(TEXT("graph shown again"), Graphs[0].bVisible);
				TestEqual(TEXT("series shown again"), Graphs[0].DataVisible, TArray<bool>({ true, true }));
			}
		});

		It(TEXT("trims a series with its row under the capture cap after the owner was removed and logged again"), [this]()
		{
			const auto LogSample = [this]()
			{
				++Fixture->Clock;
				UE_VLOG_HISTOGRAM(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("Speed"), TEXT("Forward"), FVector2D(Fixture->Clock, 1.0));
			};
			for (int32 Index = 0; Index < 4; ++Index)
			{
				LogSample();
			}
			const FName Row = Fixture->OwnerRow();
			ULogVisualizerSubsystem::RemoveOwner(Row);
			for (int32 Index = 0; Index < 6; ++Index)
			{
				LogSample();
			}
			TestEqual(TEXT("same row after the removal"), Fixture->OwnerRow(), Row);
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true, /*MaxEntries*/ 5);

			if (!TestTrue(TEXT("the owner's row exists"), FVisualLoggerDatabase::Get().ContainsRowByName(Row)))
			{
				return;
			}
			const TArray<FVisualLogDevice::FVisualLogEntryItem>& Items = FVisualLoggerDatabase::Get().GetRowByName(Row).GetItems();
			TestTrue(TEXT("trimmed"), Items.Num() < 6);
			TArray<double> ItemStamps;
			for (const FVisualLogDevice::FVisualLogEntryItem& Item : Items)
			{
				ItemStamps.Add(Item.Entry.TimeStamp);
			}
			const FVisualLoggerGraph* Graph = FVisualLoggerGraphsDatabase::Get().FindGraphByName(Row, TEXT("Speed"));
			if (!TestNotNull(TEXT("graph kept"), Graph))
			{
				return;
			}
			const FVisualLoggerGraph::FConstDataIterator DataIt = Graph->GetConstDataIterator();
			if (TestTrue(TEXT("series kept"), static_cast<bool>(DataIt)))
			{
				TestEqual(TEXT("one sample per kept entry, none from before the removal"), DataIt->TimeStamps, ItemStamps);
			}
		});

		It(TEXT("is empty for an owner without histograms and raises for unknown names"), [this]()
		{
			Fixture->Log();
			const FName Row = Fixture->OwnerRow();
			TestEqual(TEXT("no graphs"), ULogVisualizerSubsystem::GetHistogramGraphs(Row).Num(), 0);
			TestTrue(TEXT("unknown owner")
				, CaptureRaise([]() { ULogVisualizerSubsystem::GetHistogramGraphs(TEXT("Nobody")); }).Contains(TEXT("unknown owner")));
			TestTrue(TEXT("unknown graph")
				, CaptureRaise([Row]() { ULogVisualizerSubsystem::SetHistogramGraphVisible(Row, TEXT("Speed"), false); }).Contains(TEXT("no graph")));
			TestTrue(TEXT("unknown owner for a graph")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SetHistogramGraphVisible(TEXT("Nobody"), TEXT("Speed"), false); })
					.Contains(TEXT("unknown owner")));
			TestTrue(TEXT("unknown graph for a series")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SetHistogramDataVisible(TEXT("Speed"), TEXT("Side"), false); })
					.Contains(TEXT("no owner has a graph")));

			++Fixture->Clock;
			UE_VLOG_HISTOGRAM(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("Speed"), TEXT("Forward"), FVector2D(1.0, 2.0));
			ULogVisualizerSubsystem::Refresh();
			TestTrue(TEXT("unknown series")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SetHistogramDataVisible(TEXT("Speed"), TEXT("Side"), false); })
					.Contains(TEXT("no series")));
		});
	});

	Describe(TEXT("GetEventSummary"), [this]()
	{
		It(TEXT("sums counters per owner, event and tag"), [this]()
		{
			++Fixture->Clock;
			UE_VLOG_EVENTS(Fixture->Owner, FName(TEXT("TagA")), FVisualLogEventBase(TEXT("Hit"), TEXT(""), ELogVerbosity::Log));
			UE_VLOG_EVENTS(Fixture->Owner, FName(TEXT("TagB")), FVisualLogEventBase(TEXT("Hit"), TEXT(""), ELogVerbosity::Log));
			++Fixture->Clock;
			UE_VLOG_EVENTS(Fixture->Owner, FName(TEXT("TagA")), FVisualLogEventBase(TEXT("Hit"), TEXT(""), ELogVerbosity::Log));
			UE_VLOG_EVENTS(Fixture->Owner, NAME_None, FVisualLogEventBase(TEXT("Miss"), TEXT(""), ELogVerbosity::Log));
			const FName Row = Fixture->OwnerRow();

			const TArray<FVisualLoggerEventSummaryEntry> Summary = ULogVisualizerSubsystem::GetEventSummary({ Row });
			auto Count = [&Summary](const TCHAR* Event, const FName Tag)
			{
				const FVisualLoggerEventSummaryEntry* Entry = Summary.FindByPredicate([Event, Tag](const FVisualLoggerEventSummaryEntry& Candidate)
				{
					return Candidate.EventName == Event && Candidate.Tag == Tag;
				});
				return Entry ? Entry->Count : -1;
			};
			TestEqual(TEXT("Hit total"), Count(TEXT("Hit"), NAME_None), 3);
			TestEqual(TEXT("Hit under TagA"), Count(TEXT("Hit"), TEXT("TagA")), 2);
			TestEqual(TEXT("Hit under TagB"), Count(TEXT("Hit"), TEXT("TagB")), 1);
			TestEqual(TEXT("Miss total"), Count(TEXT("Miss"), NAME_None), 1);
			TestEqual(TEXT("owner on every entry")
				, Summary.FilterByPredicate([Row](const FVisualLoggerEventSummaryEntry& Entry) { return Entry.OwnerName == Row; }).Num()
				, Summary.Num());
			TestEqual(TEXT("a repeated owner counts once"), ULogVisualizerSubsystem::GetEventSummary({ Row, Row }).Num(), Summary.Num());
		});

		It(TEXT("raises for an empty list and an unknown owner"), [this]()
		{
			TestTrue(TEXT("empty"), CaptureRaise([]() { ULogVisualizerSubsystem::GetEventSummary({}); }).Contains(TEXT("empty")));
			TestTrue(TEXT("unknown")
				, CaptureRaise([]() { ULogVisualizerSubsystem::GetEventSummary({ FName(TEXT("Nobody")) }); }).Contains(TEXT("unknown owner")));
		});
	});

	Describe(TEXT("SearchLogText"), [this]()
	{
		It(TEXT("finds lines by text and by category name, case-insensitively"), [this]()
		{
			Fixture->Log(TEXT("The quick fox"));
			Fixture->Log(TEXT("slow turtle"));
			const FName Row = Fixture->OwnerRow();

			const FVisualLoggerSearchResult ByText = ULogVisualizerSubsystem::SearchLogText(TEXT("QUICK"), false);
			if (TestEqual(TEXT("one hit"), ByText.Hits.Num(), 1))
			{
				TestEqual(TEXT("hit owner"), ByText.Hits[0].OwnerName, Row);
				TestEqual(TEXT("hit entry"), ByText.Hits[0].EntryIndex, 0);
				TestEqual(TEXT("hit stamp"), ByText.Hits[0].TimeStamp, 1.0);
				TestEqual(TEXT("hit line"), ByText.Hits[0].Line, FString(TEXT("The quick fox")));
			}
			TestFalse(TEXT("not truncated"), ByText.bTruncated);
			TestEqual(TEXT("category name needs the flag"), ULogVisualizerSubsystem::SearchLogText(TEXT("ScriptingTest"), false).Hits.Num(), 0);
			TestEqual(TEXT("category name matches every line"), ULogVisualizerSubsystem::SearchLogText(TEXT("ScriptingTest"), true).Hits.Num(), 2);
			TestEqual(TEXT("no match"), ULogVisualizerSubsystem::SearchLogText(TEXT("elephant"), true).Hits.Num(), 0);
			TestTrue(TEXT("empty text raises")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SearchLogText(FString(), true); }).Contains(TEXT("empty")));
		});
	});

	Describe(TEXT("Filters"), [this]()
	{
		It(TEXT("lists categories as data arrives and reads back a set verbosity and disabled state"), [this]()
		{
			const FName Category = FRecordingFixture::CategoryName();
			Fixture->Log();
			TArray<FVisualLoggerCategoryFilterInfo> Filters = ULogVisualizerSubsystem::GetCategoryFilters();
			const FVisualLoggerCategoryFilterInfo* Info = FRecordingFixture::FindCategory(Filters, Category);
			if (!TestNotNull(TEXT("category listed"), Info))
			{
				return;
			}
			TestTrue(TEXT("in use"), Info->bInUse);
			TestTrue(TEXT("enabled by default"), Info->bEnabled);

			ULogVisualizerSubsystem::SetCategoryFilter(Category, false, EVisualLoggerVerbosity::Warning);
			Filters = ULogVisualizerSubsystem::GetCategoryFilters();
			Info = FRecordingFixture::FindCategory(Filters, Category);
			if (TestNotNull(TEXT("still listed"), Info))
			{
				TestFalse(TEXT("disabled"), Info->bEnabled);
				TestEqual(TEXT("verbosity"), Info->Verbosity, EVisualLoggerVerbosity::Warning);
			}
			TestTrue(TEXT("unknown category raises")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SetCategoryFilter(TEXT("NoSuchCategory"), true, EVisualLoggerVerbosity::Log); })
					.Contains(TEXT("no category")));
			TestTrue(TEXT("NoLogging raises")
				, CaptureRaise([Category]() { ULogVisualizerSubsystem::SetCategoryFilter(Category, true, EVisualLoggerVerbosity::NoLogging); })
					.Contains(TEXT("NoLogging")));
		});

		It(TEXT("disables all but one and enables all"), [this]()
		{
			const FName Category = FRecordingFixture::CategoryName();
			const FName Other = LogNavigation.GetCategoryName();
			++Fixture->Clock;
			UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("line"));
			UE_VLOG(Fixture->Owner, LogNavigation, Log, TEXT("nav line"));

			ULogVisualizerSubsystem::DisableAllCategoriesBut(Other);
			TArray<FVisualLoggerCategoryFilterInfo> Filters = ULogVisualizerSubsystem::GetCategoryFilters();
			const FVisualLoggerCategoryFilterInfo* Kept = FRecordingFixture::FindCategory(Filters, Other);
			const FVisualLoggerCategoryFilterInfo* Dropped = FRecordingFixture::FindCategory(Filters, Category);
			TestTrue(TEXT("kept enabled"), Kept != nullptr && Kept->bEnabled);
			TestTrue(TEXT("other disabled"), Dropped != nullptr && !Dropped->bEnabled);

			ULogVisualizerSubsystem::EnableAllCategories();
			Filters = ULogVisualizerSubsystem::GetCategoryFilters();
			Dropped = FRecordingFixture::FindCategory(Filters, Category);
			TestTrue(TEXT("enabled again"), Dropped != nullptr && Dropped->bEnabled);
			TestTrue(TEXT("unknown raises")
				, CaptureRaise([]() { ULogVisualizerSubsystem::DisableAllCategoriesBut(TEXT("NoSuchCategory")); }).Contains(TEXT("no category")));
		});

		It(TEXT("round-trips the class filter and the search string"), [this]()
		{
			AActor* Plain = Fixture->World->SpawnActor<AActor>();
			Fixture->Log();
			++Fixture->Clock;
			UE_VLOG(Plain, LogVisualLoggerScriptingTest, Log, TEXT("plain"));
			const FString TestClass = Fixture->Owner->GetClass()->GetName();
			const FString PlainClass = Plain->GetClass()->GetName();
			ULogVisualizerSubsystem::SetOwnerClassFilter({ TestClass, PlainClass });
			TestEqual(TEXT("classes"), ULogVisualizerSubsystem::GetOwnerClassFilter(), TArray<FString>({ TestClass, PlainClass }));
			ULogVisualizerSubsystem::SetOwnerClassFilter({ PlainClass });
			TestEqual(TEXT("replaced"), ULogVisualizerSubsystem::GetOwnerClassFilter(), TArray<FString>({ PlainClass }));
			ULogVisualizerSubsystem::SetOwnerClassFilter({});
			TestEqual(TEXT("cleared"), ULogVisualizerSubsystem::GetOwnerClassFilter().Num(), 0);
			TestTrue(TEXT("unknown class raises")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SetOwnerClassFilter({ TEXT("NoSuchClass") }); }).Contains(TEXT("no recorded owner")));

			ULogVisualizerSubsystem::SetLogSearchString(TEXT("needle"));
			TestEqual(TEXT("search"), ULogVisualizerSubsystem::GetLogSearchString(), FString(TEXT("needle")));
			ULogVisualizerSubsystem::SetLogSearchString(FString());
			TestEqual(TEXT("search cleared"), ULogVisualizerSubsystem::GetLogSearchString(), FString());
		});

		It(TEXT("saves and clears the persistent filters"), [this]()
		{
			ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
			const bool bWasPersistent = Settings->bPersistentFilters;
			// every save below writes the whole settings config, so it must carry the user's value instead of the fixture's override
			Settings->bResetDataWithNewSession = Fixture->WasResettingWithNewSession();
			// the persisted set is reachable only through the live filters
			// load it, copy it, and mark every category in use so the restoring save keeps it
			// the fixture restores the live filters afterwards
			const FVisualLoggerFiltersData LiveBefore = FVisualLoggerFilters::Get();
			Settings->bPersistentFilters = true;
			Settings->LoadPersistentData();
			FVisualLoggerFiltersData SavedPersisted = FVisualLoggerFilters::Get();
			for (FCategoryFilter& Filter : SavedPersisted.Categories)
			{
				Filter.bIsInUse = true;
			}
			FVisualLoggerFilters::Get().InitWith(LiveBefore);
			ON_SCOPE_EXIT
			{
				FVisualLoggerFilters::Get().InitWith(SavedPersisted);
				Settings->bPersistentFilters = true;
				Settings->SavePersistentData();
				Settings->bPersistentFilters = bWasPersistent;
				Settings->SaveConfig();
				Settings->bResetDataWithNewSession = false;
			};

			Settings->bPersistentFilters = true;
			const FName Category = FRecordingFixture::CategoryName();
			Fixture->Log();
			ULogVisualizerSubsystem::SetCategoryFilter(Category, false, EVisualLoggerVerbosity::Warning);
			ULogVisualizerSubsystem::SavePersistentFilters();
			// what was persisted is observed by loading it back over the live filters
			Settings->LoadPersistentData();
			const FCategoryFilter* Persisted = FVisualLoggerFilters::Get().Categories.FindByPredicate(
				[Category](const FCategoryFilter& Filter) { return Filter.CategoryName == Category.ToString(); });
			if (TestNotNull(TEXT("category persisted"), Persisted))
			{
				TestEqual(TEXT("persisted disabled"), Persisted->Enabled, 0u);
			}

			ULogVisualizerSubsystem::ClearPersistentFilters();
			Settings->LoadPersistentData();
			TestEqual(TEXT("cleared"), FVisualLoggerFilters::Get().Categories.Num(), 0);

			Settings->bPersistentFilters = false;
			TestTrue(TEXT("save raises when off"), CaptureRaise([]() { ULogVisualizerSubsystem::SavePersistentFilters(); }).Contains(TEXT("off")));
			TestTrue(TEXT("clear raises when off"), CaptureRaise([]() { ULogVisualizerSubsystem::ClearPersistentFilters(); }).Contains(TEXT("off")));
		});

		It(TEXT("names the Python preference in the persistent filter errors"), [this]()
		{
			ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
			const bool bWasPersistent = Settings->bPersistentFilters;
			ON_SCOPE_EXIT
			{
				Settings->bPersistentFilters = bWasPersistent;
			};
			Settings->bPersistentFilters = false;
			const FString SaveRaise = CaptureRaise([]() { ULogVisualizerSubsystem::SavePersistentFilters(); });
			const FString ClearRaise = CaptureRaise([]() { ULogVisualizerSubsystem::ClearPersistentFilters(); });
			for (const FString* Raised : { &SaveRaise, &ClearRaise })
			{
				TestTrue(TEXT("property named"), Raised->Contains(TEXT("persistent_filters")));
				TestTrue(TEXT("class named"), Raised->Contains(TEXT("unreal.LogVisualizerSettings")));
			}
		});

#if WITH_METADATA
		It(TEXT("exports the preferences to Python"), [this]()
		{
			TestTrue(TEXT("ULogVisualizerSettings carries PythonType, on which the docs and errors naming unreal.LogVisualizerSettings rely")
				, ULogVisualizerSettings::StaticClass()->HasMetaData(TEXT("PythonType")));
		});
#endif // WITH_METADATA

		It(TEXT("loads the persisted filters on the first filter call without a window, and only once"), [this]()
		{
			// an open window loads the persisted filters itself, so the script path is exercised with the store detached from it
			UE::LogVisualizer::Private::FLogVisualizerStore& Store = UE::LogVisualizer::Private::FLogVisualizerStore::Get();
			const TSharedPtr<SVisualLogger> OpenWindow = Store.GetWindow();
			Store.SetWindow(nullptr);
			ON_SCOPE_EXIT
			{
				Store.SetWindow(OpenWindow);
			};
			const TCHAR* CategoryText = TEXT("LogVisualizerPersistedTestCategory");
			const FName Category(CategoryText);
			const FScopedPersistedFilters Persisted(*Fixture, { FScopedPersistedFilters::MakeCategory(CategoryText, /*bEnabled*/ false) });

			TArray<FVisualLoggerCategoryFilterInfo> Filters = ULogVisualizerSubsystem::GetCategoryFilters();
			const FVisualLoggerCategoryFilterInfo* Info = FRecordingFixture::FindCategory(Filters, Category);
			if (!TestNotNull(TEXT("persisted category listed"), Info))
			{
				return;
			}
			TestFalse(TEXT("persisted disabled"), Info->bEnabled);

			ULogVisualizerSubsystem::SetCategoryFilter(Category, true, EVisualLoggerVerbosity::Log);
			Filters = ULogVisualizerSubsystem::GetCategoryFilters();
			Info = FRecordingFixture::FindCategory(Filters, Category);
			TestTrue(TEXT("the edit survives the next call"), Info != nullptr && Info->bEnabled);
		});

		It(TEXT("loads the persisted filters in a first-call ClearData, which then clears them"), [this]()
		{
			UE::LogVisualizer::Private::FLogVisualizerStore& Store = UE::LogVisualizer::Private::FLogVisualizerStore::Get();
			const TSharedPtr<SVisualLogger> OpenWindow = Store.GetWindow();
			Store.SetWindow(nullptr);
			ON_SCOPE_EXIT
			{
				Store.SetWindow(OpenWindow);
			};
			const TCHAR* CategoryText = TEXT("LogVisualizerPersistedTestCategory");
			const FName Category(CategoryText);
			const FScopedPersistedFilters Persisted(*Fixture, { FScopedPersistedFilters::MakeCategory(CategoryText, /*bEnabled*/ false) });

			ULogVisualizerSubsystem::ClearData();
			TestTrue(TEXT("the clear loaded them"), UE::LogVisualizer::Private::FLogVisualizerStore::Get().ArePersistentFiltersLoaded());
			TestNull(TEXT("a later call does not bring the cleared category back")
				, FRecordingFixture::FindCategory(ULogVisualizerSubsystem::GetCategoryFilters(), Category));
		});

		It(TEXT("drops the categories with the data"), [this]()
		{
			Fixture->Log();
			TestNotNull(TEXT("listed")
				, FRecordingFixture::FindCategory(ULogVisualizerSubsystem::GetCategoryFilters(), FRecordingFixture::CategoryName()));
			ULogVisualizerSubsystem::ClearData();
			TestNull(TEXT("gone"), FRecordingFixture::FindCategory(ULogVisualizerSubsystem::GetCategoryFilters(), FRecordingFixture::CategoryName()));
		});
	});

	Describe(TEXT("Rows"), [this]()
	{
		It(TEXT("selects, hides and removes owners, visible through GetOwners"), [this]()
		{
			AActor* Second = Fixture->SpawnSecondOwner();
			Fixture->Log();
			++Fixture->Clock;
			UE_VLOG(Second, LogVisualLoggerScriptingTest, Log, TEXT("second"));
			const FName First = Fixture->OwnerRow();
			const FName Other = ULogVisualizerSubsystem::GetOwnerName(Second);

			ULogVisualizerSubsystem::SelectOwners({ First }, true);
			TestEqual(TEXT("one selected"), ULogVisualizerSubsystem::GetSelectedOwners(), TArray<FName>({ First }));
			TestTrue(TEXT("flag set"), FRecordingFixture::InfoOf(First).bSelected);
			ULogVisualizerSubsystem::SelectOwners({ Other }, false);
			TestEqual(TEXT("two selected"), ULogVisualizerSubsystem::GetSelectedOwners().Num(), 2);
			ULogVisualizerSubsystem::SelectOwners({ Other }, true);
			TestEqual(TEXT("only the other"), ULogVisualizerSubsystem::GetSelectedOwners(), TArray<FName>({ Other }));
			ULogVisualizerSubsystem::SelectOwners({}, true);
			TestEqual(TEXT("none selected"), ULogVisualizerSubsystem::GetSelectedOwners().Num(), 0);

			ULogVisualizerSubsystem::SetOwnerVisible(First, false);
			TestFalse(TEXT("hidden"), FRecordingFixture::InfoOf(First).bVisibleInWindow);
			ULogVisualizerSubsystem::SetOwnerVisible(First, true);
			TestTrue(TEXT("shown"), FRecordingFixture::InfoOf(First).bVisibleInWindow);

			ULogVisualizerSubsystem::SelectOwners({ First }, true);
			ULogVisualizerSubsystem::RemoveOwner(First);
			const TArray<FVisualLoggerOwnerInfo> Left = ULogVisualizerSubsystem::GetOwners();
			if (TestEqual(TEXT("one owner left"), Left.Num(), 1))
			{
				TestEqual(TEXT("the other one"), Left[0].OwnerName, Other);
			}
			TestEqual(TEXT("removed row deselected"), ULogVisualizerSubsystem::GetSelectedOwners().Num(), 0);
		});

		It(TEXT("replays the selection and the selected row's cursor for a window built after them"), [this]()
		{
			Fixture->Log();
			Fixture->Log();
			Fixture->Log();
			const FName Row = Fixture->OwnerRow();
			ULogVisualizerSubsystem::SelectOwners({ Row }, true);
			ULogVisualizerSubsystem::SetTime(2.0);
			if (!TestEqual(TEXT("cursor on the second entry"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 1))
			{
				return;
			}

			TArray<TArray<FName>> RowSelections;
			TArray<TPair<FName, int32>> ItemSelections;
			FVisualLoggerDBEvents& Events = FVisualLoggerDatabase::Get().GetEvents();
			const FDelegateHandle RowHandle = Events.OnRowSelectionChanged.AddLambda([&RowSelections](const TArray<FName>& Rows)
			{
				RowSelections.Add(Rows);
			});
			const FDelegateHandle ItemHandle = Events.OnItemSelectionChanged.AddLambda(
				[&ItemSelections](const FVisualLoggerDBRow& DBRow, const int32 ItemIndex)
			{
				ItemSelections.Emplace(DBRow.GetOwnerName(), ItemIndex);
			});
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().ReplayDatabaseEvents();
			Events.OnRowSelectionChanged.Remove(RowHandle);
			Events.OnItemSelectionChanged.Remove(ItemHandle);

			if (TestEqual(TEXT("one row selection event"), RowSelections.Num(), 1))
			{
				TestEqual(TEXT("with the selected rows"), RowSelections[0], TArray<FName>({ Row }));
			}
			if (TestEqual(TEXT("one item selection event"), ItemSelections.Num(), 1))
			{
				TestEqual(TEXT("for the selected row"), ItemSelections[0].Key, Row);
				TestEqual(TEXT("at its cursor"), ItemSelections[0].Value, 1);
			}
		});

		It(TEXT("raises for unknown owners and an empty selection"), [this]()
		{
			TestTrue(TEXT("select")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SelectOwners({ FName(TEXT("Nobody")) }, false); }).Contains(TEXT("unknown owner")));
			TestTrue(TEXT("empty"), CaptureRaise([]() { ULogVisualizerSubsystem::SelectOwners({}, false); }).Contains(TEXT("empty")));
			TestTrue(TEXT("visible")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SetOwnerVisible(TEXT("Nobody"), false); }).Contains(TEXT("unknown owner")));
			TestTrue(TEXT("remove"), CaptureRaise([]() { ULogVisualizerSubsystem::RemoveOwner(TEXT("Nobody")); }).Contains(TEXT("unknown owner")));
		});

		// Opens the window for a row case; false, with an info line, when there is no user interface to open it in.
		const auto OpenWindowFor = [this](TOptional<FScopedWindow>& Window) -> bool
		{
			if (!FSlateApplication::IsInitialized())
			{
				AddInfo(TEXT("Slate is not initialized, so there is no window to open; the case does not apply"));
				return false;
			}
			Window.Emplace(*Fixture);
			if (!TestTrue(TEXT("window open"), ULogVisualizerSubsystem::IsWindowOpen()))
			{
				return false;
			}
			// the user's Ignore Trivial Logs, and the class filter and search string the window loaded, would hide the rows these cases log
			// the fixture restores all three
			GetMutableDefault<ULogVisualizerSettings>()->bIgnoreTrivialLogs = false;
			ULogVisualizerSubsystem::SetOwnerClassFilter({});
			ULogVisualizerSubsystem::SetLogSearchString(FString());
			return true;
		};

		It(TEXT("hides and reports the rows of other classes after SetOwnerClassFilter with the window open"), [this, OpenWindowFor]()
		{
			const FTwoClassOwners Owners(*Fixture);
			TOptional<FScopedWindow> Window;
			if (!OpenWindowFor(Window))
			{
				return;
			}
			const FVisualLoggerDatabase& Database = FVisualLoggerDatabase::Get();

			ULogVisualizerSubsystem::SetOwnerClassFilter({ Owners.TestClass });
			TestTrue(TEXT("own class reported visible"), FRecordingFixture::InfoOf(Owners.TestRow).bVisibleInWindow);
			TestFalse(TEXT("other class reported hidden"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);
			TestFalse(TEXT("other class hidden in the window"), Database.IsRowVisible(Owners.PlainRow));

			ULogVisualizerSubsystem::SetOwnerClassFilter({ Owners.PlainClass });
			TestFalse(TEXT("swapped: first class reported hidden"), FRecordingFixture::InfoOf(Owners.TestRow).bVisibleInWindow);
			TestTrue(TEXT("swapped: second class reported visible"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);
			TestFalse(TEXT("swapped: first class hidden in the window"), Database.IsRowVisible(Owners.TestRow));
			TestTrue(TEXT("swapped: second class shown in the window"), Database.IsRowVisible(Owners.PlainRow));

			ULogVisualizerSubsystem::SetOwnerClassFilter({});
			TestTrue(TEXT("cleared: first reported visible"), FRecordingFixture::InfoOf(Owners.TestRow).bVisibleInWindow);
			TestTrue(TEXT("cleared: second reported visible"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);
			TestTrue(TEXT("cleared: first shown in the window"), Database.IsRowVisible(Owners.TestRow));
			TestTrue(TEXT("cleared: second shown in the window"), Database.IsRowVisible(Owners.PlainRow));
		});

		It(TEXT("deselects the rows SetOwnerClassFilter hides with the window open"), [this, OpenWindowFor]()
		{
			const FTwoClassOwners Owners(*Fixture);
			TOptional<FScopedWindow> Window;
			if (!OpenWindowFor(Window))
			{
				return;
			}
			ULogVisualizerSubsystem::SelectOwners({ Owners.TestRow, Owners.PlainRow }, true);
			if (!TestEqual(TEXT("both selected"), ULogVisualizerSubsystem::GetSelectedOwners().Num(), 2))
			{
				return;
			}

			ULogVisualizerSubsystem::SetOwnerClassFilter({ Owners.TestClass });
			TestEqual(TEXT("only the row of the kept class stays selected"), ULogVisualizerSubsystem::GetSelectedOwners(), TArray<FName>({ Owners.TestRow }));
		});

		It(TEXT("keeps a class-filtered row reported hidden after a new entry and a category change"), [this, OpenWindowFor]()
		{
			const FTwoClassOwners Owners(*Fixture);
			TOptional<FScopedWindow> Window;
			if (!OpenWindowFor(Window))
			{
				return;
			}
			ULogVisualizerSubsystem::SetOwnerClassFilter({ Owners.TestClass });

			++Fixture->Clock;
			UE_VLOG(Owners.Plain, LogVisualLoggerScriptingTest, Log, TEXT("plain again"));
			TestFalse(TEXT("after a new entry"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);

			ULogVisualizerSubsystem::SetCategoryFilter(FRecordingFixture::CategoryName(), true, EVisualLoggerVerbosity::Log);
			TestFalse(TEXT("after a category change"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);
			TestTrue(TEXT("own class still reported visible"), FRecordingFixture::InfoOf(Owners.TestRow).bVisibleInWindow);
		});

		It(TEXT("reports a trivial row hidden with Ignore Trivial Logs on and the window open"), [this, OpenWindowFor]()
		{
			const FTwoClassOwners Owners(*Fixture);
			Fixture->Log();
			TOptional<FScopedWindow> Window;
			if (!OpenWindowFor(Window))
			{
				return;
			}
			ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
			Settings->bIgnoreTrivialLogs = true;
			Settings->TrivialLogsThreshold = 1;
			TestTrue(TEXT("two entries pass"), FRecordingFixture::InfoOf(Owners.TestRow).bVisibleInWindow);
			TestFalse(TEXT("one entry is trivial"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);
		});

		It(TEXT("reports SetOwnerVisible, which shows a class-filtered row while the filters still hide it"), [this, OpenWindowFor]()
		{
			const FTwoClassOwners Owners(*Fixture);
			TOptional<FScopedWindow> Window;
			if (!OpenWindowFor(Window))
			{
				return;
			}
			ULogVisualizerSubsystem::SetOwnerVisible(Owners.PlainRow, false);
			TestFalse(TEXT("hidden by script"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);
			ULogVisualizerSubsystem::SetOwnerVisible(Owners.PlainRow, true);
			TestTrue(TEXT("shown by script"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);

			ULogVisualizerSubsystem::SetOwnerClassFilter({ Owners.TestClass });
			ULogVisualizerSubsystem::SetOwnerVisible(Owners.PlainRow, true);
			TestTrue(TEXT("drawn in the window"), FVisualLoggerDatabase::Get().IsRowVisible(Owners.PlainRow));
			TestFalse(TEXT("still reported hidden by the class filter"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);
		});

		It(TEXT("reports neither the class filter nor trivial rows without a window"), [this]()
		{
			const FTwoClassOwners Owners(*Fixture);
			UE::LogVisualizer::Private::FLogVisualizerStore& Store = UE::LogVisualizer::Private::FLogVisualizerStore::Get();
			const TSharedPtr<SVisualLogger> OpenWindow = Store.GetWindow();
			Store.SetWindow(nullptr);
			ON_SCOPE_EXIT
			{
				Store.SetWindow(OpenWindow);
			};
			ULogVisualizerSettings* Settings = GetMutableDefault<ULogVisualizerSettings>();
			Settings->bIgnoreTrivialLogs = true;
			Settings->TrivialLogsThreshold = 1;

			{
				// an open window, and the view of a closed one, which outlives it, recompute rows on the filter broadcast
				FOnFiltersChanged& OnFiltersChanged = FLogVisualizer::Get().GetEvents().OnFiltersChanged;
				FOnFiltersChanged DetachedListeners = MoveTemp(OnFiltersChanged);
				ULogVisualizerSubsystem::SetOwnerClassFilter({ Owners.TestClass });
				OnFiltersChanged = MoveTemp(DetachedListeners);
			}
			TestTrue(TEXT("row flag untouched"), FVisualLoggerDatabase::Get().IsRowVisible(Owners.PlainRow));
			TestTrue(TEXT("other class reported visible"), FRecordingFixture::InfoOf(Owners.PlainRow).bVisibleInWindow);
		});
	});

	Describe(TEXT("Time"), [this]()
	{
		It(TEXT("moves selected owners with SetTime and leaves the others"), [this]()
		{
			AActor* Second = Fixture->SpawnSecondOwner();
			for (int32 Index = 0; Index < 3; ++Index)
			{
				++Fixture->Clock;
				UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("first"));
				UE_VLOG(Second, LogVisualLoggerScriptingTest, Log, TEXT("second"));
			}
			const FName First = Fixture->OwnerRow();
			const FName Other = ULogVisualizerSubsystem::GetOwnerName(Second);

			ULogVisualizerSubsystem::SelectOwners({ First }, true);
			ULogVisualizerSubsystem::SetTime(2.0);
			TestEqual(TEXT("time"), ULogVisualizerSubsystem::GetTime(), 2.0);
			TestEqual(TEXT("selected moved"), FRecordingFixture::InfoOf(First).CurrentEntryIndex, 1);
			TestEqual(TEXT("unselected stayed"), FRecordingFixture::InfoOf(Other).CurrentEntryIndex, -1);
			ULogVisualizerSubsystem::SetTime(100.0);
			TestEqual(TEXT("clamped to the data"), ULogVisualizerSubsystem::GetTime(), 3.0);
			TestEqual(TEXT("selected at the end"), FRecordingFixture::InfoOf(First).CurrentEntryIndex, 2);

			ULogVisualizerSubsystem::ClearData();
			TestTrue(TEXT("no data raises"), CaptureRaise([]() { ULogVisualizerSubsystem::SetTime(1.0); }).Contains(TEXT("no recorded data")));
		});

		It(TEXT("steps an unselected owner's entry and frames the camera on it"), [this]()
		{
			Fixture->Log(TEXT("one"));
			Fixture->Log(TEXT("two"));
			Fixture->Log(TEXT("three"));
			const FName Row = Fixture->OwnerRow();
			TestTrue(TEXT("no current entry raises")
				, CaptureRaise([Row]() { ULogVisualizerSubsystem::FrameCameraOnCurrentEntry(Row); }).Contains(TEXT("no current entry")));

			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::First);
			TestEqual(TEXT("first"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 0);
			TestEqual(TEXT("time follows"), ULogVisualizerSubsystem::GetTime(), 1.0);
			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Next);
			TestEqual(TEXT("next"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 1);
			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Last);
			TestEqual(TEXT("last"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 2);
			ULogVisualizerSubsystem::SetTime(2.0);
			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Next);
			TestEqual(TEXT("next at the end stays"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 2);
			TestEqual(TEXT("next at the end keeps the time"), ULogVisualizerSubsystem::GetTime(), 2.0);
			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Previous, 2);
			TestEqual(TEXT("two back"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 0);
			TestEqual(TEXT("time back"), ULogVisualizerSubsystem::GetTime(), 1.0);
			ULogVisualizerSubsystem::SetTime(2.0);
			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Previous);
			TestEqual(TEXT("previous at the start stays"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 0);
			TestEqual(TEXT("previous at the start keeps the time"), ULogVisualizerSubsystem::GetTime(), 2.0);
			// headless automation has no editor viewport, so framing then reports that instead of silently doing nothing
			const bool bHasViewport = GEditor != nullptr && !GEditor->GetAllViewportClients().IsEmpty();
			const FString FrameRaise = CaptureRaise([Row]() { ULogVisualizerSubsystem::FrameCameraOnCurrentEntry(Row); });
			TestTrue(TEXT("frames, or says there is nothing to frame")
				, bHasViewport ? FrameRaise.IsEmpty() : FrameRaise.Contains(TEXT("no editor viewport")));

			TestTrue(TEXT("count below one raises")
				, CaptureRaise([Row]() { ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Next, 0); })
					.Contains(TEXT("at least 1")));
			TestTrue(TEXT("unknown raises")
				, CaptureRaise([]() { ULogVisualizerSubsystem::StepOwnerEntry(TEXT("Nobody"), EVisualLoggerEntryStep::Next); })
					.Contains(TEXT("unknown owner")));
			TestTrue(TEXT("unknown camera raises")
				, CaptureRaise([]() { ULogVisualizerSubsystem::FrameCameraOnCurrentEntry(TEXT("Nobody")); }).Contains(TEXT("unknown owner")));
		});

		It(TEXT("raises SetTime once every row was removed"), [this]()
		{
			Fixture->Log();
			ULogVisualizerSubsystem::RemoveOwner(Fixture->OwnerRow());
			if (!TestEqual(TEXT("no rows left"), FVisualLoggerDatabase::Get().NumberOfRows(), 0))
			{
				return;
			}
			TestTrue(TEXT("no data raises"), CaptureRaise([]() { ULogVisualizerSubsystem::SetTime(1.0); }).Contains(TEXT("no recorded data")));
		});

		It(TEXT("steps Next to the last visible entry, and not at all when every later entry is hidden"), [this]()
		{
			for (int32 Index = 0; Index < 5; ++Index)
			{
				Fixture->Log();
			}
			const FName Row = Fixture->OwnerRow();
			FVisualLoggerDBRow& DBRow = FVisualLoggerDatabase::Get().GetRowByName(Row);
			if (!TestEqual(TEXT("five entries"), DBRow.GetItems().Num(), 5))
			{
				return;
			}
			// the window hides the entries its filters reject
			// without one, they are hidden as it would hide them
			DBRow.SetItemVisibility(3, false);
			DBRow.SetItemVisibility(4, false);
			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::First);
			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Next);
			if (!TestEqual(TEXT("at the second entry"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 1))
			{
				return;
			}

			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Next, 10);
			TestEqual(TEXT("a step past the visible entries ends on the last of them"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 2);
			TestEqual(TEXT("time at its stamp"), ULogVisualizerSubsystem::GetTime(), 3.0);

			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Next);
			TestEqual(TEXT("no visible entry ahead keeps the entry"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 2);
			TestEqual(TEXT("and the time"), ULogVisualizerSubsystem::GetTime(), 3.0);
		});

		It(TEXT("steps Previous to the first visible entry, and not at all when every earlier entry is hidden"), [this]()
		{
			for (int32 Index = 0; Index < 5; ++Index)
			{
				Fixture->Log();
			}
			const FName Row = Fixture->OwnerRow();
			FVisualLoggerDBRow& DBRow = FVisualLoggerDatabase::Get().GetRowByName(Row);
			if (!TestEqual(TEXT("five entries"), DBRow.GetItems().Num(), 5))
			{
				return;
			}
			DBRow.SetItemVisibility(0, false);
			DBRow.SetItemVisibility(1, false);
			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Last);
			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Previous);
			if (!TestEqual(TEXT("at the fourth entry"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 3))
			{
				return;
			}

			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Previous, 10);
			TestEqual(TEXT("a step past the visible entries ends on the first of them"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 2);
			TestEqual(TEXT("time at its stamp"), ULogVisualizerSubsystem::GetTime(), 3.0);

			ULogVisualizerSubsystem::StepOwnerEntry(Row, EVisualLoggerEntryStep::Previous);
			TestEqual(TEXT("no visible entry behind keeps the entry"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 2);
			TestEqual(TEXT("and the time"), ULogVisualizerSubsystem::GetTime(), 3.0);
		});

		It(TEXT("scrubs a selected row to its latest stamp at or before the time whatever the arrival order, the later arrival on a tie"), [this]()
		{
			// a flush between two logs makes them separate entries, even with the second stamped earlier
			Fixture->Clock = 1;
			UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("one"));
			Fixture->Clock = 3;
			UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("three"));
			UVisualLoggerRecordingLibrary::FlushRecording();
			Fixture->Clock = 2;
			UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("two"));
			// another owner stretches the data range past 3, so the scrub to 3.5 is not clamped
			AActor* Second = Fixture->SpawnSecondOwner();
			Fixture->Clock = 4;
			UE_VLOG(Second, LogVisualLoggerScriptingTest, Log, TEXT("four"));
			const auto Stamps = [this]()
			{
				TArray<double> Result;
				for (const FVisualLoggerRecordedEntry& Entry : Fixture->AllEntries())
				{
					Result.Add(Entry.Entry.TimeStamp);
				}
				return Result;
			};
			if (!TestEqual(TEXT("three entries in arrival order"), Stamps(), TArray<double>({ 1.0, 3.0, 2.0 })))
			{
				return;
			}
			const FName Row = Fixture->OwnerRow();
			ULogVisualizerSubsystem::SelectOwners({ Row }, true);

			// the scrub entry point SetTime uses
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetScrubTime(3.5);
			TestEqual(TEXT("the entry stamped 3, not the later arrival stamped 2"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 1);

			Fixture->Clock = 3;
			UE_VLOG(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("three again"));
			if (!TestEqual(TEXT("a second entry stamped 3"), Stamps(), TArray<double>({ 1.0, 3.0, 2.0, 3.0 })))
			{
				return;
			}
			UE::LogVisualizer::Private::FLogVisualizerStore::Get().SetScrubTime(3.5);
			TestEqual(TEXT("the later of two equal stamps"), FRecordingFixture::InfoOf(Row).CurrentEntryIndex, 3);
		});
	});

	Describe(TEXT("Toggles"), [this]()
	{
		It(TEXT("toggles graphs only with histogram data"), [this]()
		{
			Fixture->Log();
			TestTrue(TEXT("raises without histograms")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SetGraphsVisualizationEnabled(true); }).Contains(TEXT("histogram")));
			++Fixture->Clock;
			UE_VLOG_HISTOGRAM(Fixture->Owner, LogVisualLoggerScriptingTest, Log, TEXT("Speed"), TEXT("Forward"), FVector2D(1.0, 2.0));
			ULogVisualizerSubsystem::SetGraphsVisualizationEnabled(true);
			TestTrue(TEXT("enabled"), ULogVisualizerSubsystem::IsGraphsVisualizationEnabled());
			ULogVisualizerSubsystem::SetGraphsVisualizationEnabled(false);
			TestFalse(TEXT("disabled"), ULogVisualizerSubsystem::IsGraphsVisualizationEnabled());
		});

		It(TEXT("round-trips auto-scroll, which jumps to the latest entry and ends on a scrub"), [this]()
		{
			Fixture->Log(TEXT("one"));
			Fixture->Log(TEXT("two"));
			ULogVisualizerSubsystem::Refresh();
			ULogVisualizerSubsystem::SetAutoScrollEnabled(true);
			TestTrue(TEXT("enabled"), ULogVisualizerSubsystem::IsAutoScrollEnabled());
			TestEqual(TEXT("at the latest entry"), ULogVisualizerSubsystem::GetTime(), 2.0);
			Fixture->Log(TEXT("three"));
			ULogVisualizerSubsystem::Refresh();
			TestEqual(TEXT("follows new data"), ULogVisualizerSubsystem::GetTime(), 3.0);
			ULogVisualizerSubsystem::SetTime(1.0);
			TestFalse(TEXT("scrub ends it"), ULogVisualizerSubsystem::IsAutoScrollEnabled());
			ULogVisualizerSubsystem::SetAutoScrollEnabled(false);
			TestFalse(TEXT("disabled"), ULogVisualizerSubsystem::IsAutoScrollEnabled());
		});

		It(TEXT("round-trips the far clipping distance"), [this]()
		{
			const double Was = ULogVisualizerSubsystem::GetFarClippingDistance();
			ON_SCOPE_EXIT
			{
				ULogVisualizerSubsystem::SetFarClippingDistance(Was);
			};
			ULogVisualizerSubsystem::SetFarClippingDistance(1234.0);
			TestEqual(TEXT("distance"), ULogVisualizerSubsystem::GetFarClippingDistance(), 1234.0);
			TestTrue(TEXT("negative raises")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SetFarClippingDistance(-1.0); }).Contains(TEXT("at least 0")));
			TestTrue(TEXT("NaN raises")
				, CaptureRaise([]() { ULogVisualizerSubsystem::SetFarClippingDistance(std::numeric_limits<double>::quiet_NaN()); })
					.Contains(TEXT("finite")));
		});
	});

	Describe(TEXT("Availability"), [this]()
	{
		It(TEXT("reports each action with its reason"), [this]()
		{
			Fixture->Log();
			FVisualLoggerActionAvailability Availability = ULogVisualizerSubsystem::GetActionAvailability();
			TestTrue(TEXT("refresh while recording"), Availability.bRefresh);
			TestTrue(TEXT("refresh reason empty"), Availability.RefreshReason.IsEmpty());
			// the fixture's world is a bare game world, so the free camera's PIE requirement fails deterministically
			const UWorld* CurrentWorld = FLogVisualizer::Get().GetWorld();
			if (TestTrue(TEXT("no PIE session during the test"), CurrentWorld == nullptr || !CurrentWorld->IsPlayInEditor()))
			{
				TestFalse(TEXT("no free camera outside PIE"), Availability.bFreeCamera);
				TestFalse(TEXT("free camera reason given"), Availability.FreeCameraReason.IsEmpty());
			}
			TestFalse(TEXT("no graphs"), Availability.bGraphs);
			TestTrue(TEXT("graphs reason"), Availability.GraphsReason.Contains(TEXT("histogram")));
			TestTrue(TEXT("save"), Availability.bSave);
			TestTrue(TEXT("clear"), Availability.bClear);

			ULogVisualizerSubsystem::SetDataCaptureEnabled(false);
			Availability = ULogVisualizerSubsystem::GetActionAvailability();
			TestFalse(TEXT("no refresh without an intake"), Availability.bRefresh);
			TestTrue(TEXT("intake reason"), Availability.RefreshReason.Contains(TEXT("nothing captures")));
			TestTrue(TEXT("Refresh raises the same reason")
				, CaptureRaise([]() { ULogVisualizerSubsystem::Refresh(); }).Contains(TEXT("nothing captures")));
			ULogVisualizerSubsystem::SetDataCaptureEnabled(true);

			FVisualLogger::Get().SetIsRecording(false);
			Availability = ULogVisualizerSubsystem::GetActionAvailability();
			TestFalse(TEXT("no refresh when not recording"), Availability.bRefresh);
			TestTrue(TEXT("refresh reason"), Availability.RefreshReason.Contains(TEXT("not recording")));
			TestTrue(TEXT("Refresh raises not recording")
				, CaptureRaise([]() { ULogVisualizerSubsystem::Refresh(); }).Contains(TEXT("not recording")));
		});

		It(TEXT("raises enabling the free camera with the reason and disables silently"), [this]()
		{
			const FString Raise = CaptureRaise([]() { ULogVisualizerSubsystem::SetFreeCameraEnabled(true); });
			TestTrue(TEXT("raised"), Raise.Contains(TEXT("SetFreeCameraEnabled")));
			TestTrue(TEXT("with the availability reason"), Raise.Contains(ULogVisualizerSubsystem::GetActionAvailability().FreeCameraReason));
			TestTrue(TEXT("disable never raises"), CaptureRaise([]() { ULogVisualizerSubsystem::SetFreeCameraEnabled(false); }).IsEmpty());
		});
	});

	Describe(TEXT("Window"), [this]()
	{
		It(TEXT("opens and reports the window"), [this]()
		{
			if (!FSlateApplication::IsInitialized())
			{
				AddInfo(TEXT("Slate is not initialized, so there is no window to open; the case does not apply"));
				return;
			}
			const bool bWasOpen = ULogVisualizerSubsystem::IsWindowOpen();
			Fixture->Log();
			ULogVisualizerSubsystem::Refresh();
			ULogVisualizerSubsystem::OpenWindow();
			TestTrue(TEXT("open"), ULogVisualizerSubsystem::IsWindowOpen());
			// the window shows what was captured before it opened
			TestEqual(TEXT("data kept"), ULogVisualizerSubsystem::GetOwners().Num(), 1);
			if (!bWasOpen)
			{
				const FTabId WindowTab(UE::LogVisualizer::Private::FLogVisualizerStore::WindowTabName);
				if (TSharedPtr<SDockTab> Tab = FGlobalTabmanager::Get()->FindExistingLiveTab(WindowTab))
				{
					// the closing window saves the whole settings config whenever its widget goes, so the user's value stays for the rest of the case
					GetMutableDefault<ULogVisualizerSettings>()->bResetDataWithNewSession = Fixture->WasResettingWithNewSession();
					Tab->RequestCloseTab();
				}
			}
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && UE_DEBUG_VISUALIZER_TOOL_ENABLED && UE_DEBUG_RECORDING_USING_VLOG
