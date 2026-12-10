// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerDefines.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_DEBUG_RECORDING_USING_VLOG

#include "Blueprint/ScriptExceptionCapture.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "InstancedActorsEditorScriptingLibrary.h"
#include "InstancedActorsTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Tests/AutomationCommon.h"
#include "UObject/ObjectKey.h"
#include "UObject/Package.h"
#include "VisualLogger/VisualLoggerCategoryFilter.h"
#include "VisualLogger/VisualLoggerTypes.h"

namespace UE::InstancedActorsTestSuite::AuditPersistence
{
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

	// Collects every Visual Logger text line the logger flushes while it is added.
	class FLineCaptureDevice : public FVisualLogDevice
	{
	public:
		struct FCapturedLine
		{
			FObjectKey Owner;
			FName Category;
			ELogVerbosity::Type Verbosity = ELogVerbosity::NoLogging;
			FString Line;
		};

		virtual void Serialize(const UObject* LogOwner, const FName& InOwnerName, const FName& InOwnerDisplayName, const FName& InOwnerClassName
			, const FVisualLogEntry& InLogEntry) override
		{
			FScopeLock Lock(&LinesCS);
			for (const FVisualLogLine& LogLine : InLogEntry.LogLines)
			{
				Lines.Add({ FObjectKey(LogOwner), LogLine.Category, LogLine.Verbosity.GetValue(), LogLine.Line });
			}
		}

		TArray<FCapturedLine> Lines;
		// FlushEntry can call Serialize from a logging worker thread
		FCriticalSection LinesCS;
	};

	/**
	 * Records LogInstancedActors into a capture device for the scope, set up the way the Log Visualizer's own spec does: recording on, AI logging
	 * enabled, no block list, no verbosity filter, the category allowed to record, labels included. Restores all of it on destruction.
	 */
	class FScopedRecordingCapture
	{
	public:
		explicit FScopedRecordingCapture(bool bRecord = true)
		{
			FVisualLogger& Logger = FVisualLogger::Get();
			bWasRecording = FVisualLogger::IsRecording();
			bWasLoggingDisabled = GEngine->bDisableAILogging;
			bWasBlockingAllCategories = Logger.IsBlockedForAllCategories();
			bWasUsingVerbosityFilter = FVisualLogger::IsUsingVerbosityFilterWhenRecording();
			bHadCategoryState = FVisualLogger::ReadCategoryFilterPackedState(LogInstancedActors.GetCategoryName(), SavedCategoryState);

			// entries pending from before the scope go to the devices that are already there
			Logger.Flush();
			GEngine->bDisableAILogging = false;
			Logger.BlockAllCategories(false);
			FVisualLogger::SetUseVerbosityFilterWhenRecordingState(false);
			FVisualLogger::SetCategoryShouldRecord(LogInstancedActors.GetCategoryName(), true);
			FVisualLogger::SetCategoryRecordLabel(LogInstancedActors.GetCategoryName(), true);
			Logger.AddDevice(&Device);
			// SetIsRecording stops recording to file even when the recording state does not change
			if (bWasRecording != bRecord)
			{
				Logger.SetIsRecording(bRecord);
			}
		}

		~FScopedRecordingCapture()
		{
			FVisualLogger& Logger = FVisualLogger::Get();
			Logger.Flush();
			Logger.RemoveDevice(&Device);
			if (FVisualLogger::IsRecording() != bWasRecording)
			{
				Logger.SetIsRecording(bWasRecording);
			}
			GEngine->bDisableAILogging = bWasLoggingDisabled;
			Logger.BlockAllCategories(bWasBlockingAllCategories);
			FVisualLogger::SetUseVerbosityFilterWhenRecordingState(bWasUsingVerbosityFilter);
			// a category first registered inside the scope keeps the registry default, which records like the forced state
			if (bHadCategoryState)
			{
				FVisualLogger::ApplyFilterToCategory(LogInstancedActors.GetCategoryName(), SavedCategoryState
					, static_cast<uint16>(UE::VisualLogger::EFilterField::All));
			}
		}

		// The LogInstancedActors Error lines recorded on Owner's row that contain Text, after flushing what is pending.
		int32 CountErrors(const UObject* Owner, const FString& Text)
		{
			FVisualLogger::Get().Flush();
			FScopeLock Lock(&Device.LinesCS);
			int32 Count = 0;
			for (const FLineCaptureDevice::FCapturedLine& Captured : Device.Lines)
			{
				if (Captured.Owner == FObjectKey(Owner) && Captured.Category == LogInstancedActors.GetCategoryName()
					&& Captured.Verbosity == ELogVerbosity::Error && Captured.Line.Contains(Text))
				{
					++Count;
				}
			}
			return Count;
		}

	private:
		FLineCaptureDevice Device;
		bool bWasRecording = false;
		bool bWasLoggingDisabled = false;
		bool bWasBlockingAllCategories = false;
		bool bWasUsingVerbosityFilter = false;
		bool bHadCategoryState = false;
		uint32 SavedCategoryState = 0;
	};

	// An EditorPreview world, which is not a game world and needs no subsystems. Torn down with the scope.
	class FScopedPreviewWorld
	{
	public:
		FScopedPreviewWorld()
			: World(UWorld::CreateWorld(EWorldType::EditorPreview, /*bInformEngineOfWorld*/false
				, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("InstancedActorsAuditPersistencePreviewWorld"))))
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
}

BEGIN_DEFINE_SPEC(FInstancedActorsAuditPersistenceSpec, "System.Mass.Scripting.InstancedActors.AuditPersistence"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	FString ScriptedAudit(UWorld* World, FString& OutRaise)
	{
		FString Path;
		OutRaise = UE::InstancedActorsTestSuite::AuditPersistence::CaptureRaise([&Path, World]()
		{
			Path = UInstancedActorsEditorScriptingLibrary::AuditPersistence(World);
		});
		return Path;
	}

	static bool IsCommandRegistered()
	{
		IConsoleObject* ConsoleObject = IConsoleManager::Get().FindConsoleObject(TEXT("IA.AuditPersistence"));
		return ConsoleObject != nullptr && ConsoleObject->AsCommand() != nullptr;
	}
END_DEFINE_SPEC(FInstancedActorsAuditPersistenceSpec)

void FInstancedActorsAuditPersistenceSpec::Define()
{
	using namespace UE::InstancedActorsTestSuite::AuditPersistence;

	It(TEXT("raises for a None world"), [this]()
	{
		FString Raise;
		const FString Path = ScriptedAudit(nullptr, Raise);
		TestTrue(TEXT("Raise names the world"), Raise.Contains(TEXT("World is None")));
		TestTrue(TEXT("No path"), Path.IsEmpty());
	});

	It(TEXT("raises for a destroyed world"), [this]()
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::EditorPreview, /*bInformEngineOfWorld*/false
			, MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("InstancedActorsAuditPersistenceDestroyedWorld")));
		if (!TestNotNull(TEXT("World"), World))
		{
			return;
		}
		World->DestroyWorld(/*bInformEngineOfWorld*/false);
		World->RemoveFromRoot();
		World->MarkAsGarbage();
		FString Raise;
		const FString Path = ScriptedAudit(World, Raise);
		TestTrue(TEXT("Raise names the destroyed world"), Raise.Contains(TEXT("is destroyed")));
		TestTrue(TEXT("No path"), Path.IsEmpty());
	});

	It(TEXT("raises and records for a world that is not a game world, without reaching the command"), [this]()
	{
		FScopedPreviewWorld Preview;
		if (!TestNotNull(TEXT("Preview world"), Preview.Get()))
		{
			return;
		}
		FScopedRecordingCapture Capture;
		// a class allow-list that excludes UWorld would otherwise drop the world's row
		FVisualLogger::Get().AddObjectToAllowList(*Preview.Get());
		FString Raise;
		const FString Path = ScriptedAudit(Preview.Get(), Raise);
		TestTrue(TEXT("Raise says it is not a game world"), Raise.Contains(TEXT("is not a game world")));
		TestTrue(TEXT("No path"), Path.IsEmpty());
		TestEqual(TEXT("One entry on the world's row"), Capture.CountErrors(Preview.Get(), TEXT("IA.AuditPersistence called for non-game world"))
			, 1);
	});

	It(TEXT("writes the audit file of a game world and returns its path"), [this]()
	{
		FTestWorldWrapper Game;
		if (!TestTrue(TEXT("Game test world"), Game.CreateTestWorld(EWorldType::Game) && Game.GetTestWorld() != nullptr))
		{
			return;
		}
		FString Raise;
		const FString Path = ScriptedAudit(Game.GetTestWorld(), Raise);
		if (!IsCommandRegistered())
		{
			TestTrue(TEXT("Raise says the command is missing"), Raise.Contains(TEXT("is not registered")));
		}
		else if (TestTrue(TEXT("No raise"), Raise.IsEmpty()))
		{
			TestFalse(TEXT("Path is absolute"), FPaths::IsRelative(Path));
			TestTrue(TEXT("Audit file exists"), IFileManager::Get().FileExists(*Path));
			TestTrue(TEXT("Audit file is JSON"), Path.EndsWith(TEXT(".json")));
			IFileManager::Get().Delete(*Path);
		}
		Game.DestroyTestWorld(/*bForceGarbageCollect*/false);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_DEBUG_RECORDING_USING_VLOG
