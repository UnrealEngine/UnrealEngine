// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsDebug.h"
#include "VisualLogger/VisualLogger.h"
#include "VisualLogger/VisualLoggerDefines.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_DEBUG_RECORDING_USING_VLOG && WITH_INSTANCEDACTORS_DEBUG

#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "InstancedActorsData.h"
#include "InstancedActorsManager.h"
#include "InstancedActorsScriptingTestTypes.h"
#include "InstancedActorsTypes.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UObject/ObjectKey.h"
#include "VisualLogger/VisualLoggerCategoryFilter.h"
#include "VisualLogger/VisualLoggerTypes.h"

namespace UE::InstancedActorsTestSuite::MovedManager
{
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
			for (const FVisualLogLine& LogLine : InLogEntry.LogLines)
			{
				Lines.Add({ FObjectKey(LogOwner), LogLine.Category, LogLine.Verbosity.GetValue(), LogLine.Line });
			}
		}

		TArray<FCapturedLine> Lines;
	};

	/**
	 * Records LogInstancedActors into a capture device for the scope, set up the way the Log Visualizer's own spec does: recording on, AI logging
	 * enabled, no block list, no verbosity filter, the category recording with its label. Restores all of it on destruction.
	 */
	class FScopedRecordingCapture
	{
	public:
		explicit FScopedRecordingCapture(bool bRecord = true)
		{
			using namespace UE::VisualLogger;
			FVisualLogger& Logger = FVisualLogger::Get();
			const FName CategoryName = LogInstancedActors.GetCategoryName();
			bWasRecording = FVisualLogger::IsRecording();
			bWasLoggingDisabled = GEngine->bDisableAILogging;
			bWasBlockingAllCategories = Logger.IsBlockedForAllCategories();
			bWasUsingVerbosityFilter = FVisualLogger::IsUsingVerbosityFilterWhenRecording();
			if (!FVisualLogger::ReadCategoryFilterPackedState(CategoryName, SavedCategoryState))
			{
				// the row the category's first UE_VLOG would register, not the FName setters' All caps
				FCategoryFilterPackedState SeededState;
				SeededState.SetRecordingMaxVerbosity(LogInstancedActors.GetVerbosity());
				SeededState.SetRenderingMaxVerbosity(LogInstancedActors.GetVerbosity());
				SavedCategoryState = SeededState.Word;
			}

			// entries pending from before the scope go to the devices that are already there
			Logger.Flush();
			GEngine->bDisableAILogging = false;
			Logger.BlockAllCategories(false);
			FVisualLogger::SetUseVerbosityFilterWhenRecordingState(false);
			FCategoryFilterPackedState ForcedState(0);
			ForcedState.SetShouldRecord(true);
			ForcedState.SetShouldRecordLabel(true);
			FVisualLogger::ApplyFilterToCategory(CategoryName, ForcedState.Word
				, static_cast<uint16>(EFilterField::ShouldRecord | EFilterField::RecordLabel));
			Logger.AddDevice(&Device);
			// SetIsRecording stops a file recording even when the recording state does not change
			if (bRecord != bWasRecording)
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
			FVisualLogger::ApplyFilterToCategory(LogInstancedActors.GetCategoryName(), SavedCategoryState
				, static_cast<uint16>(UE::VisualLogger::EFilterField::All));
		}

		// The LogInstancedActors Error lines recorded on Owner's row that contain Text, after flushing what is pending.
		int32 CountErrors(const UObject* Owner, const FString& Text)
		{
			FVisualLogger::Get().Flush();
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
		uint32 SavedCategoryState = 0;
	};

	const TCHAR* const MovedText = TEXT("has moved since initial registration");

	// A game world with one manager holding one instance, its root made Movable so the engine does not refuse a move, before BeginPlay.
	struct FManagerFixture
	{
		FManagerFixture()
		{
			if (!Wrapper.CreateTestWorld(EWorldType::Game) || Wrapper.GetTestWorld() == nullptr)
			{
				return;
			}
			Manager = Wrapper.GetTestWorld()->SpawnActor<AInstancedActorsManager>(FVector::ZeroVector, FRotator::ZeroRotator);
			if (Manager == nullptr || Manager->GetRootComponent() == nullptr)
			{
				Manager = nullptr;
				return;
			}
			UInstancedActorsData& InstanceData = Manager->GetOrCreateActorInstanceData(
				AInstancedActorsScriptingTestMeshActor::StaticClass(), FInstancedActorsTagSet(), /*bCreateEditorPreviewISMCs*/false);
			InstanceData.AddInstance(FTransform::Identity, /*bWorldSpace*/true);
			Manager->GetRootComponent()->SetMobility(EComponentMobility::Movable);
		}

		~FManagerFixture()
		{
			Wrapper.DestroyTestWorld(/*bForceGarbageCollect*/false);
		}

		UWorld* World() const
		{
			return Wrapper.GetTestWorld();
		}

		// BeginPlay registers the manager with the world's Instanced Actors subsystem; false when it did not.
		bool BeginPlayAndRegister() const
		{
			Manager->DispatchBeginPlay();
			return Manager->GetManagerHandle().IsValid();
		}

		FTestWorldWrapper Wrapper;
		AInstancedActorsManager* Manager = nullptr;
	};
}

BEGIN_DEFINE_SPEC(FInstancedActorsMovedManagerSpec, "System.Mass.Scripting.InstancedActors.MovedManager"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FInstancedActorsMovedManagerSpec)

void FInstancedActorsMovedManagerSpec::Define()
{
	using namespace UE::InstancedActorsTestSuite::MovedManager;

	It(TEXT("reports a registered manager that moves, at the move"), [this]()
	{
		FManagerFixture Fixture;
		if (!TestNotNull(TEXT("Manager"), Fixture.Manager) || !TestTrue(TEXT("Manager registered"), Fixture.BeginPlayAndRegister()))
		{
			return;
		}
		AddExpectedErrorPlain(MovedText, EAutomationExpectedErrorFlags::Contains, 1);
		FScopedRecordingCapture Capture;
		Fixture.Manager->SetActorLocation(FVector(500.0, 0.0, 0.0));
		TestEqual(TEXT("One entry on the manager's row"), Capture.CountErrors(Fixture.Manager, MovedText), 1);
	});

	It(TEXT("reports nothing for a manager that has not registered"), [this]()
	{
		FManagerFixture Fixture;
		if (!TestNotNull(TEXT("Manager"), Fixture.Manager))
		{
			return;
		}
		FScopedRecordingCapture Capture;
		Fixture.Manager->SetActorLocation(FVector(500.0, 0.0, 0.0));
		TestEqual(TEXT("No entry"), Capture.CountErrors(Fixture.Manager, MovedText), 0);
	});

	It(TEXT("reports nothing for a re-attach that keeps the world transform"), [this]()
	{
		FManagerFixture Fixture;
		if (!TestNotNull(TEXT("Manager"), Fixture.Manager) || !TestTrue(TEXT("Manager registered"), Fixture.BeginPlayAndRegister()))
		{
			return;
		}
		AActor* Parent = Fixture.World()->SpawnActor<AInstancedActorsScriptingTestEmptyActor>(FVector(300.0, 0.0, 0.0), FRotator::ZeroRotator);
		if (!TestNotNull(TEXT("Parent"), Parent) || !TestNotNull(TEXT("Parent root"), Parent->GetRootComponent()))
		{
			return;
		}
		Parent->GetRootComponent()->SetMobility(EComponentMobility::Movable);
		FScopedRecordingCapture Capture;
		// what the PCG interop does when it moves a resource to another actor
		Fixture.Manager->AttachToActor(Parent, FAttachmentTransformRules::KeepWorldTransform);
		Fixture.Manager->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
		TestEqual(TEXT("No entry"), Capture.CountErrors(Fixture.Manager, MovedText), 0);
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR && UE_DEBUG_RECORDING_USING_VLOG && WITH_INSTANCEDACTORS_DEBUG
