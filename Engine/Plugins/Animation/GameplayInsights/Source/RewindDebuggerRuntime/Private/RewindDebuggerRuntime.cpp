// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_TRACE_BASED_DEBUGGERS

#include "RewindDebuggerRuntime/RewindDebuggerRuntime.h"

#include "EngineUtils.h"
#include "Features/IModularFeatures.h"
#include "GameFramework/Pawn.h"
#include "ObjectTrace.h"
#include "RemoteSessionsManager.h"
#include "RewindDebuggerRuntimeInterface/IRewindDebuggerRuntimeExtension.h"
#include "UObject/UObjectIterator.h"

DEFINE_LOG_CATEGORY(LogRewindDebuggerRuntime)

namespace RewindDebugger
{

	FRewindDebuggerRuntime* FRewindDebuggerRuntime::InternalInstance = nullptr;

	FRewindDebuggerRuntime::FRewindDebuggerRuntime()
		: FRuntimeModule(LogRewindDebuggerRuntime, UE::RewindDebugger::DebuggerGuid)
	{
		DebuggerName = TEXT("RewindDebugger");
		AutoRecordCommand = TEXT("StartRewindDebuggerRecording");
		HostAddressCommand = TEXT("HostAddress");
	}

	void FRewindDebuggerRuntime::Initialize()
	{
		InternalInstance = new FRewindDebuggerRuntime();
	}
	
	void FRewindDebuggerRuntime::Shutdown()
	{
		delete InternalInstance;
		InternalInstance = nullptr;
	}

	void FRewindDebuggerRuntime::StartRecording()
	{
		using namespace UE::TraceBasedDebuggers;
		FRuntimeModule::StartRecording(FStartRecordingCommandMessage
			{
				.Target = TEXT("127.0.0.1"),
				.RecordingMode = ERecordingMode::Live,
				.TransportMode = ETraceTransportMode::TraceServer
			});
	}

	static void IterateExtensions(TFunction<void(IRewindDebuggerRuntimeExtension* Extension)> IteratorFunction)
	{
		// update extensions
		IModularFeatures& ModularFeatures = IModularFeatures::Get();

		const int32 NumExtensions = ModularFeatures.GetModularFeatureImplementationCount(IRewindDebuggerRuntimeExtension::ModularFeatureName);
		for (int32 ExtensionIndex = 0; ExtensionIndex < NumExtensions; ++ExtensionIndex)
		{
			IRewindDebuggerRuntimeExtension* Extension = static_cast<IRewindDebuggerRuntimeExtension*>(ModularFeatures.GetModularFeatureImplementation(IRewindDebuggerRuntimeExtension::ModularFeatureName, ExtensionIndex));
			IteratorFunction(Extension);
		}
	}

	void FRewindDebuggerRuntime::OnEnableRequiredTraceChannelsInternal()
	{

	}

	void FRewindDebuggerRuntime::OnRecordingStartingInternal()
	{
#if OBJECT_TRACE_ENABLED
		FObjectTrace::Reset();
#endif

		ClearRecording.Broadcast();
	
		// update extensions
		IterateExtensions([](IRewindDebuggerRuntimeExtension* Extension)
			{
				Extension->Clear();
			}
		);
	}

	void FRewindDebuggerRuntime::OnRecordingStartedInternal()
	{
		// Previous implementation calling the following code was executed on the game thread
		// after calling FTraceAuxiliary::Start, but we are now waiting for the connection
		// to be ready (i.e. FTraceAuxiliary::OnConnection) which comes from a worker thread.
		// Extensions code in 'RecordingStarted' might require to run on the Game thread so this
		// is why we defer the callbacks.
		ExecuteOnGameThread(UE_SOURCE_LOCATION, [this]
			{
#if OBJECT_TRACE_ENABLED
				// trace each play-in-editor world, and all the actors in it.
				for (TObjectIterator<UWorld> World; World; ++World)
				{

					FObjectTrace::ResetWorldElapsedTime(*World);
				}

#endif // OBJECT_TRACE_ENABLED

				UE::Trace::ToggleChannel(TEXT("Object"), true);
				UE::Trace::ToggleChannel(TEXT("ObjectProperties"), true);
				UE::Trace::ToggleChannel(TEXT("Frame"), true);


				for (TObjectIterator<UWorld> World; World; ++World)
				{
					TRACE_WORLD(*World);

					for (TActorIterator<AController> Iterator(*World); Iterator; ++Iterator)
					{
						if (APawn* Pawn = Iterator->GetPawn())
						{
							TRACE_PAWN_POSSESS(static_cast<UObject*>(*Iterator), static_cast<UObject*>(Pawn));
						}
					}
				}

				// update extensions
				IterateExtensions([](IRewindDebuggerRuntimeExtension* Extension)
					{
						Extension->RecordingStarted();
					}
				);
			});

		RecordingStarted.Broadcast();
	}

	void FRewindDebuggerRuntime::OnRecordingStartFailedInternal(const FText& FailureReason)
	{
		RecordingStartFailed.Broadcast(FailureReason);
	}

	void FRewindDebuggerRuntime::OnRecordingStoppedInternal()
	{
		// update extensions
		IterateExtensions([](IRewindDebuggerRuntimeExtension* Extension)
			{
				Extension->RecordingStopped();
			}
		);

		RecordingStopped.Broadcast();
	}
}

#endif // WITH_TRACE_BASED_DEBUGGERS