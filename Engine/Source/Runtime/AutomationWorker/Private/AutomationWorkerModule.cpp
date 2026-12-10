// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AutomationWorkerModule.h"

#include "Algo/Reverse.h"
#include "AutomationAnalytics.h"
#include "AutomationWorkerMessages.h"
#include "AutomationTestExcludelist.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "MessageEndpoint.h"
#include "MessageEndpointBuilder.h"
#include "JsonObjectConverter.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"

#if WITH_ENGINE
	#include "Engine/Engine.h"
	#include "Engine/GameViewportClient.h"
	#include "ImageUtils.h"
	#include "Tests/AutomationCommon.h"
	#include "UnrealClient.h"
	#include "RHIFeatureLevel.h"
	#include "RHIStrings.h"
#endif

#include "ProfilingDebugging/CpuProfilerTrace.h"

#if WITH_EDITOR
	#include "AssetRegistry/AssetRegistryModule.h"
#endif


#define LOCTEXT_NAMESPACE "AutomationTest"

DEFINE_LOG_CATEGORY_STATIC(LogAutomationWorker, Log, All);

IMPLEMENT_MODULE(FAutomationWorkerModule, AutomationWorker);

/* IModuleInterface interface
 *****************************************************************************/

void FAutomationWorkerModule::StartupModule()
{
	Initialize();

	FAutomationTestFramework::Get().PreTestingEvent.AddRaw(this, &FAutomationWorkerModule::HandlePreTestingEvent);
	FAutomationTestFramework::Get().PostTestingEvent.AddRaw(this, &FAutomationWorkerModule::HandlePostTestingEvent);
	FAutomationTestFramework::Get().OnAfterAllTestsEvent.AddRaw(this, &FAutomationWorkerModule::OnAllAutomationTestsComplete);
}

void FAutomationWorkerModule::ShutdownModule()
{
	// Cleanup cancels any in-flight flow and abandons the OnExecutorTestComplete delegate
	// bound via CreateRaw(this, ...). Without this, a late delegate fire after module unload
	// would be a use-after-free on the destroyed worker.
	if (CurrentExecutor.IsValid())
	{
		CurrentExecutor->Cleanup();
		CurrentExecutor.Reset();
	}

	FAutomationTestFramework::Get().PreTestingEvent.RemoveAll(this);
	FAutomationTestFramework::Get().PostTestingEvent.RemoveAll(this);
	FAutomationTestFramework::Get().OnAfterAllTestsEvent.RemoveAll(this);
}

bool FAutomationWorkerModule::SupportsDynamicReloading()
{
	return true;
}


/* IAutomationWorkerModule interface
 *****************************************************************************/

void FAutomationWorkerModule::Tick()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AutomationWorker_Tick);

	// Executor-owned tests self-tick via FTSTicker and report completion through
	// OnExecutorTestComplete. Skip the regular latent/network pump only while an
	// executor test is actively executing — once the executor reports completion
	// (GIsAutomationTesting=false), regular tests between dispatches can drain
	// their latent commands normally.
	const bool bExecutorDrivingTest = CurrentExecutor.IsValid() && GIsAutomationTesting;
	if (!bExecutorDrivingTest)
	{
		//execute latent commands from the previous frame.  Gives the rest of the engine a turn to tick before closing the test
		bool bAllLatentCommandsComplete  = ExecuteLatentCommands();
		if (bAllLatentCommandsComplete)
		{
			//if we were running the latent commands as a result of executing a network command, report that we are now done
			if (bExecutingNetworkCommandResults)
			{
				ReportNetworkCommandComplete();
				bExecutingNetworkCommandResults = false;
			}

			//if the controller has requested the next network command be executed
			if (bExecuteNextNetworkCommand)
			{
				//execute network commands if there are any queued up and our role is appropriate
				bool bAllNetworkCommandsComplete = ExecuteNetworkCommands();
				if (bAllNetworkCommandsComplete)
				{
					ReportTestComplete();
				}

				//we've now executed a network command which may have enqueued further latent actions
				bExecutingNetworkCommandResults = true;

				//do not execute anything else until expressly told to by the controller
				bExecuteNextNetworkCommand = false;
			}
		}
	}

	if (MessageEndpoint.IsValid())
	{
		MessageEndpoint->ProcessInbox();
	}

	const double Now = FPlatformTime::Seconds();
	if (Now >= NextForgetSeconds)
	{
		constexpr double ForgetIntervalSeconds = 60.0;
		NextForgetSeconds = Now + ForgetIntervalSeconds;
		ForgetSilentReplies(Now);
	}
}


/* ISessionManager implementation
 *****************************************************************************/

bool FAutomationWorkerModule::ExecuteLatentCommands()
{
	bool bAllLatentCommandsComplete = false;
	
	if (GIsAutomationTesting)
	{
		// Ensure that latent automation commands have time to execute
		bAllLatentCommandsComplete = FAutomationTestFramework::Get().ExecuteLatentCommands();
	}
	
	return bAllLatentCommandsComplete;
}


bool FAutomationWorkerModule::ExecuteNetworkCommands()
{
	bool bAllLatentCommandsComplete = false;
	
	if (GIsAutomationTesting)
	{
		// Ensure that latent automation commands have time to execute
		bAllLatentCommandsComplete = FAutomationTestFramework::Get().ExecuteNetworkCommands();
	}

	return bAllLatentCommandsComplete;
}


void FAutomationWorkerModule::Initialize()
{
	if (FPlatformProcess::SupportsMultithreading())
	{
		// initialize messaging
		MessageEndpoint = FMessageEndpoint::Builder("FAutomationWorkerModule")
			.Handling<FAutomationWorkerFindWorkers>(this, &FAutomationWorkerModule::HandleFindWorkersMessage)
			.Handling<FAutomationWorkerNextNetworkCommandReply>(this, &FAutomationWorkerModule::HandleNextNetworkCommandReplyMessage)
			.Handling<FAutomationWorkerPing>(this, &FAutomationWorkerModule::HandlePingMessage)
			.Handling<FAutomationWorkerStartTestSession>(this, &FAutomationWorkerModule::HandleStartTestSession)
			.Handling<FAutomationWorkerStopTestSession>(this, &FAutomationWorkerModule::HandleStopTestSession)
			.Handling<FAutomationWorkerRequestTests>(this, &FAutomationWorkerModule::HandleRequestTestsMessage)
			.Handling<FAutomationWorkerRunTests>(this, &FAutomationWorkerModule::HandleRunTestsMessage)
			.Handling<FAutomationWorkerImageComparisonResults>(this, &FAutomationWorkerModule::HandleScreenShotCompared)
			.Handling<FAutomationWorkerTestDataResponse>(this, &FAutomationWorkerModule::HandleTestDataRetrieved)
			.Handling<FAutomationWorkerStopTests>(this, &FAutomationWorkerModule::HandleStopTestsMessage)
			.WithInbox();

		if (MessageEndpoint.IsValid())
		{
			MessageEndpoint->Subscribe<FAutomationWorkerFindWorkers>();
		}

		bExecuteNextNetworkCommand = true;		
	}
	else
	{
		bExecuteNextNetworkCommand = false;
	}
	ExecutionCount = INDEX_NONE;
	bExecutingNetworkCommandResults = false;
	bSendAnalytics = false;

	FParse::Value(FCommandLine::Get(), TEXT("-DeviceTag="), DeviceTag);
}

void FAutomationWorkerModule::ReportNetworkCommandComplete()
{
	if (GIsAutomationTesting)
	{
		SendMessage(
			FMessageEndpoint::MakeMessage<FAutomationWorkerRequestNextNetworkCommand>(ExecutionCount, CurrentDispatchId),
			FAutomationWorkerRequestNextNetworkCommand::StaticStruct(),
			TestRequesterAddress);
		if (StopTestEvent.IsBound())
		{
			// this is a local test; the message to continue will never arrive, so lets not wait for it
			bExecuteNextNetworkCommand = true;
		}
	}
}

// Send the results to the controller
void FAutomationWorkerModule::SendTestResultReply(bool bSuccess, const FAutomationTestExecutionInfo& ExecutionInfo)
{
	FAutomationWorkerRunTestsReply* Message = FMessageEndpoint::MakeMessage<FAutomationWorkerRunTestsReply>();

	Message->TestName = TestName;
	Message->ExecutionCount = ExecutionCount;
	Message->DispatchId = CurrentDispatchId;
	Message->State = bSuccess ? EAutomationState::Success : EAutomationState::Fail;
	Message->Duration = ExecutionInfo.Duration;
	// Prune log entries if it is a success to reduce foot print.
	if (bPruneLogsOnSuccess && bSuccess)
	{
		Message->Entries = ExecutionInfo.GetEntries().FilterByPredicate([](const FAutomationExecutionEntry& Entry)
		{
			return Entry.Event.Type != EAutomationEventType::Info || Entry.Event.Context != TEXT("log");
		});
	}
	else
	{
		Message->Entries = ExecutionInfo.GetEntries();
	}
	Message->WarningTotal = ExecutionInfo.GetWarningTotal();
	Message->ErrorTotal = ExecutionInfo.GetErrorTotal();

	// sending though the endpoint will free Message memory, so analytics need to be sent first
	if (bSendAnalytics)
	{
		if (!FAutomationAnalytics::IsInitialized())
		{
			FAutomationAnalytics::Initialize();
		}
		FAutomationAnalytics::FireEvent_AutomationTestResults(Message, BeautifiedTestName);
		TArray<FString> AnalyticsItemsCopy = ExecutionInfo.AnalyticsItems;
		SendAnalyticsEvents(AnalyticsItemsCopy);
	}

	if (ExecutionInfo.TelemetryItems.Num() > 0)
	{
		HandleTelemetryData(ExecutionInfo.TelemetryStorage, FullTestPath, ExecutionInfo.TelemetryItems);
	}

	SendRunTestsReply(Message, TestRequesterAddress, true);
}

// Every terminal answer to a RunTests goes out through here, so a controller that lost it is answered from the copy without a second run.
void FAutomationWorkerModule::SendRunTestsReply(FAutomationWorkerRunTestsReply* Reply, const FMessageAddress& ControllerAddress, bool bTestRan)
{
	// Only the newest request's reply is kept; an older controller's request carries no id, is never asked about again and leaves no record.
	if (Reply->DispatchId != 0)
	{
		FControllerRecord& Record = FindOrAddControllerRecord(ControllerAddress);
		if (Reply->DispatchId == Record.LastDispatchId)
		{
			Record.bHasReply = true;
			Record.bTestRan = bTestRan;
			Record.bReplyForgotten = false;
			Record.Reply = *Reply;
		}
	}
	SendMessage(Reply, Reply->StaticStruct(), ControllerAddress);
}

void FAutomationWorkerModule::ReplyWithoutRunning(const FAutomationWorkerRunTests& Message, const FMessageAddress& ControllerAddress,
	EAutomationState State, EAutomationEventType EventType, const FString& Text)
{
	FAutomationWorkerRunTestsReply* OutMessage = FMessageEndpoint::MakeMessage<FAutomationWorkerRunTestsReply>();
	OutMessage->TestName = Message.TestName;
	OutMessage->ExecutionCount = Message.ExecutionCount;
	OutMessage->DispatchId = Message.DispatchId;
	OutMessage->State = State;
	OutMessage->Entries.Add(FAutomationExecutionEntry(FAutomationEvent(EventType, Text)));
	OutMessage->ErrorTotal = EventType == EAutomationEventType::Error ? 1 : 0;
	SendRunTestsReply(OutMessage, ControllerAddress, false);
}

FAutomationWorkerModule::FControllerRecord& FAutomationWorkerModule::FindOrAddControllerRecord(const FMessageAddress& ControllerAddress)
{
	FControllerRecord& Record = Controllers.FindOrAdd(ControllerAddress);
	Record.LastHeardSeconds = FPlatformTime::Seconds();
	return Record;
}

void FAutomationWorkerModule::ForgetSilentReplies(double Now)
{
	// A waiting controller pings every check interval, so one silent past its retention has moved on. Once a minute, so pings cost no scan.
	for (TPair<FMessageAddress, FControllerRecord>& Pair : Controllers)
	{
		FControllerRecord& Record = Pair.Value;
		if (Record.bHasReply && Now - Record.LastHeardSeconds > Record.ReplyRetentionSeconds)
		{
			Record.Reply = FAutomationWorkerRunTestsReply();
			Record.bHasReply = false;
			Record.bTestRan = false;
			Record.bReplyForgotten = true;
		}
	}
}

// Reset local state
void FAutomationWorkerModule::ResetTestState()
{
	TestRequesterAddress.Invalidate();
	ExecutionCount = INDEX_NONE;
	CurrentDispatchId = 0;
	TestName.Empty();
	FullTestPath.Empty();
	BeautifiedTestName.Empty();
	bExecuteNextNetworkCommand = false;
	bExecutingNetworkCommandResults = false;
	StopTestEvent.Unbind();
}

void FAutomationWorkerModule::ReportTestComplete()
{
	if (GIsAutomationTesting)
	{
		//see if there are any more network commands left to execute
		FAutomationTestFramework::Get().ExecuteLatentCommands();

		//structure to track error/warning/log messages
		FAutomationTestExecutionInfo ExecutionInfo;
		bool bSuccess = FAutomationTestFramework::Get().StopTest(ExecutionInfo);

		if (StopTestEvent.IsBound())
		{
			StopTestEvent.Execute(bSuccess, TestName, ExecutionInfo);
		}
		else
		{
			SendTestResultReply(bSuccess, ExecutionInfo);
		}

		ResetTestState();
	}
}

void FAutomationWorkerModule::OnExecutorTestComplete(const FString& InFullTestPath, const FAutomationTestExecutionInfo& ExecutionInfo)
{
	if (GIsAutomationTesting)
	{
		SendTestResultReply(ExecutionInfo.bSuccessful, ExecutionInfo);
		ResetTestState();
		GIsAutomationTesting = false;
	}
}

void FAutomationWorkerModule::OnAllAutomationTestsComplete()
{
	if (CurrentExecutor.IsValid())
	{
		CurrentExecutor->Cleanup();
		CurrentExecutor.Reset();
		// Executor Cleanup abandons any in-flight OnComplete (per interface contract). Clear
		// worker-side state too so a subsequent RunTests request isn't rejected by the
		// "worker is already running" guard in HandleRunTestsMessage.
		ResetTestState();
		GIsAutomationTesting = false;
	}
}

void FAutomationWorkerModule::SendTests( const FMessageAddress& ControllerAddress )
{
	LLM_SCOPE_BYNAME(TEXT("AutomationTest/Worker"));
	FAutomationWorkerRequestTestsReplyComplete* Reply = FMessageEndpoint::MakeMessage<FAutomationWorkerRequestTestsReplyComplete>();
	for( int32 TestIndex = 0; TestIndex < TestInfo.Num(); TestIndex++ )
	{
		Reply->Tests.Emplace(FAutomationWorkerSingleTestReply(TestInfo[TestIndex]));
	}

	UE_LOGF(LogAutomationWorker, Log, "Set %d tests to %ls", TestInfo.Num(), *ControllerAddress.ToString());

	SendMessage(Reply, Reply->StaticStruct(), ControllerAddress);
}

void FAutomationWorkerModule::SendMessage(FAutomationWorkerMessageBase* Message, UScriptStruct* TypeInfo, const FMessageAddress& ControllerAddress)
{
	check(nullptr != Message);

	Message->InstanceId = FApp::GetInstanceId();
	MessageEndpoint->Send(
		Message,
		TypeInfo,
		EMessageFlags::Reliable, // Enables UdpMessaging acknowledges and retransmits; TcpMessaging ignores the flag.
		nullptr,
		TArrayBuilder<FMessageAddress>().Add(ControllerAddress),
		FTimespan::Zero(),
		FDateTime::MaxValue());
}

/* FAutomationWorkerModule callbacks
 *****************************************************************************/

void FAutomationWorkerModule::HandleFindWorkersMessage(const FAutomationWorkerFindWorkers& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	UE_LOGF(LogAutomationWorker, Log, "Received FindWorkersMessage from %ls", *Context->GetSender().ToString());

	// Set the Instance name to be the same as the session browser. This information should be shared at some point
	if ((Message.SessionId == FApp::GetSessionId()) && (Message.Changelist == 10000))
	{
#if WITH_EDITOR
		//If the asset registry is loading assets then we'll wait for it to stop before running our automation tests.
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		if (AssetRegistryModule.Get().IsLoadingAssets())
		{
			if (!AssetRegistryModule.Get().OnFilesLoaded().IsBoundToObject(this))
			{
				AssetRegistryModule.Get().OnFilesLoaded().AddLambda([this, Context] {
						SendWorkerFound(Context->GetSender());
					}
				);
				GLog->Logf(ELogVerbosity::Log, TEXT("...Forcing Asset Registry Load For Automation"));
			}
		}
		else
#endif
		{
			//If the registry is not loading then we'll just go ahead and run our tests.
			SendWorkerFound(Context->GetSender());
		}
	}
	else
	{
		UE_LOGF(LogAutomationWorker, Verbose, "Ignoring FindWorkersMessage from %ls: SessionId %ls (expected %ls)",
			*Context->GetSender().ToString(), *Message.SessionId.ToString(), *FApp::GetSessionId().ToString());
	}
}


void FAutomationWorkerModule::SendWorkerFound(const FMessageAddress& ControllerAddress)
{
	FAutomationWorkerFindWorkersResponse* Response = FMessageEndpoint::MakeMessage<FAutomationWorkerFindWorkersResponse>();

	FString OSMajorVersionString, OSSubVersionString;
	FPlatformMisc::GetOSVersions(OSMajorVersionString, OSSubVersionString);

	FString OSVersionString = OSMajorVersionString + TEXT(" ") + OSSubVersionString;
	FString CPUModelString = FPlatformMisc::GetCPUBrand().TrimStart();

	FString DeviceName = DeviceTag.IsEmpty() ? FPlatformProcess::ComputerName() : DeviceTag;

	Response->DeviceName = DeviceName;
	Response->InstanceName = FApp::GetInstanceName();
	Response->Platform = FPlatformProperties::PlatformName();
	Response->SessionId = FApp::GetSessionId();
	Response->OSVersionName = OSVersionString;
	Response->ModelName = FPlatformMisc::GetDefaultDeviceProfileName();
	Response->GPUName = FPlatformMisc::GetPrimaryGPUBrand();
	Response->CPUModelName = CPUModelString;
	Response->RAMInGB = FPlatformMemory::GetPhysicalGBRam();
	Response->RHIName = FApp::GetGraphicsRHI();
#if WITH_ENGINE && WITH_AUTOMATION_TESTS
	Response->RenderModeName = AutomationCommon::GetRenderDetailsString();
#else
	Response->RenderModeName = TEXT("Unknown");
#endif

	SendMessage(Response, Response->StaticStruct(), ControllerAddress);
}


void FAutomationWorkerModule::HandleNextNetworkCommandReplyMessage( const FAutomationWorkerNextNetworkCommandReply& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context )
{
	UE_LOGF(LogAutomationWorker, Log, "Received NextNetworkCommandReplyMessage from %ls", *Context->GetSender().ToString());

	// A cue for a test that was stopped or finished since, or another controller's with a colliding id, must not advance the one running now.
	if (Message.DispatchId != 0 && (Message.DispatchId != CurrentDispatchId || Context->GetSender() != TestRequesterAddress))
	{
		UE_LOGF(LogAutomationWorker, Log, "Ignoring NextNetworkCommandReplyMessage for request %u, not the one running", Message.DispatchId);
		return;
	}

	// Allow the next command to execute
	bExecuteNextNetworkCommand = true;

	// We should never be executing sub-commands of a network command when we're waiting for a cue for the next network command
	check(bExecutingNetworkCommandResults == false);
}


void FAutomationWorkerModule::HandlePingMessage( const FAutomationWorkerPing& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context )
{
	// The controller's fence rides on every ping, so a fence message that was lost takes effect here; then the pong reports the result.
	ApplyFence(Context->GetSender(), Message.StopThroughDispatchId);

	// Report what we are running, so the controller can tell a worker that took its request from one that never started it.
	FAutomationWorkerPong* PongMessage = FMessageEndpoint::MakeMessage<FAutomationWorkerPong>();
	PongMessage->CurrentDispatchId = CurrentDispatchId;
	PongMessage->bReportsDispatchId = true;
	PongMessage->bRunningATest = IsRunningATest();
	PongMessage->bRunningYourRequest = IsRunningATest() && TestRequesterAddress == Context->GetSender();
	PongMessage->bAnswersDuplicateRequests = true;
	// Only the pinging controller's own record: another controller's dispatch ids can collide with its. A ping creates none.
	if (FControllerRecord* Record = Controllers.Find(Context->GetSender()))
	{
		Record->LastHeardSeconds = FPlatformTime::Seconds();
		PongMessage->LastCompletedDispatchId = (Record->bHasReply && Record->bTestRan) ? Record->Reply.DispatchId : 0;
		PongMessage->LastReceivedDispatchId = Record->LastDispatchId;
		PongMessage->bLastReceivedWasResend = Record->bLastRequestResent;
	}
	PongMessage->PingSequence = Message.PingSequence;
	SendMessage(PongMessage, PongMessage->StaticStruct(), Context->GetSender());
}


void FAutomationWorkerModule::HandleStartTestSession( const FAutomationWorkerStartTestSession& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context )
{
	UE_LOGF(LogAutomationWorker, Log, "Received StartTestSession from %ls", *Context->GetSender().ToString());

	FAutomationTestFramework::Get().ResetTests();
	ActiveSection.Empty();
	FAutomationTestFramework::Get().OnBeforeAllTestsEvent.Broadcast();
}

void FAutomationWorkerModule::HandleStopTestSession(const FAutomationWorkerStopTestSession& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	UE_LOGF(LogAutomationWorker, Log, "Received StopTestSession from %ls", *Context->GetSender().ToString());

	ApplyFence(Context->GetSender(), Message.StopThroughDispatchId);

	// Unwind Active Section
	TriggerSectionNotifications();

	FAutomationTestFramework::Get().OnAfterAllTestsEvent.Broadcast();
}


void FAutomationWorkerModule::HandleRequestTestsMessage( const FAutomationWorkerRequestTests& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context )
{
	UE_LOGF(LogAutomationWorker, Log, "Received RequestTestsMessage from %ls", *Context->GetSender().ToString());

	FAutomationTestFramework::Get().LoadTestModules();
	FAutomationTestFramework::Get().SetDeveloperDirectoryIncluded(Message.DeveloperDirectoryIncluded);
	FAutomationTestFramework::Get().SetRequestedTestFilter((EAutomationTestFlags)Message.RequestedTestFlags);
	FAutomationTestFramework::Get().GetValidTestNames( TestInfo );

	SendTests(Context->GetSender());
}


void FAutomationWorkerModule::HandlePreTestingEvent()
{
#if WITH_ENGINE
	FAutomationTestFramework::Get().OnScreenshotCaptured().BindRaw(this, &FAutomationWorkerModule::HandleScreenShotCapturedWithName);
	FAutomationTestFramework::Get().OnScreenshotAndTraceCaptured().BindRaw(this, &FAutomationWorkerModule::HandleScreenShotAndTraceCapturedWithName);
	FAutomationTestFramework::Get().OnScreenshotComparisonReport.AddRaw(this, &FAutomationWorkerModule::HandleScreenShotComparisonReport);
#endif
}


void FAutomationWorkerModule::HandlePostTestingEvent()
{
#if WITH_ENGINE
	FAutomationTestFramework::Get().OnScreenshotAndTraceCaptured().Unbind();
	FAutomationTestFramework::Get().OnScreenshotCaptured().Unbind();
	FAutomationTestFramework::Get().OnScreenshotComparisonReport.RemoveAll(this);
#endif
}


void FAutomationWorkerModule::HandleScreenShotCompared(const FAutomationWorkerImageComparisonResults& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(AutomationWorker_ComparisonResult);
	UE_LOGF(LogAutomationWorker, Log, "Received ScreenShotCompared from %ls", *Context->GetSender().ToString());

	if (Message.UniqueId != ActiveScreenshotComparisonId)
	{
		UE_LOGF(LogAutomationWorker, Log, "Ignoring unexpected screenshot comparison result for %ls", *Message.ScreenshotPath);
		return;
	}

	// Image comparison finished.
	FAutomationScreenshotCompareResults CompareResults;
	CompareResults.UniqueId = Message.UniqueId;
	CompareResults.ScreenshotPath = Message.ScreenshotPath;
	CompareResults.bWasNew = Message.bNew;
	CompareResults.bWasSimilar = Message.bSimilar;
	CompareResults.MaxLocalDifference = Message.MaxLocalDifference;
	CompareResults.GlobalDifference = Message.GlobalDifference;
	CompareResults.ErrorMessage = Message.ErrorMessage;

	FAutomationTestFramework::Get().NotifyScreenshotComparisonComplete(CompareResults);
}

void FAutomationWorkerModule::HandleTestDataRetrieved(const FAutomationWorkerTestDataResponse& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	UE_LOGF(LogAutomationWorker, Log, "Received TestDataRetrieved from %ls", *Context->GetSender().ToString());

	FAutomationTestFramework::Get().NotifyTestDataRetrieved(Message.bIsNew, Message.JsonData);
}

void FAutomationWorkerModule::HandlePerformanceDataRetrieved(const FAutomationWorkerPerformanceDataResponse& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	UE_LOGF(LogAutomationWorker, Log, "Received PerformanceDataRetrieved from %ls", *Context->GetSender().ToString());

	FAutomationTestFramework::Get().NotifyPerformanceDataRetrieved(Message.bSuccess, Message.ErrorMessage);
}

#if WITH_ENGINE
void FAutomationWorkerModule::HandleScreenShotComparisonReport(const FAutomationScreenshotCompareResults& Results)
{
	FAutomationWorkerImageComparisonResults* Message = FMessageEndpoint::MakeMessage<FAutomationWorkerImageComparisonResults>();

	Message->ScreenshotPath = Results.ScreenshotPath;
	Message->DispatchId = CurrentDispatchId;
	Message->UniqueId = Results.UniqueId;
	Message->bNew = Results.bWasNew;
	Message->bSimilar = Results.bWasSimilar;
	Message->ErrorMessage = Results.ErrorMessage;
	Message->MaxLocalDifference = Results.MaxLocalDifference;
	Message->GlobalDifference = Results.GlobalDifference;
	Message->IncomingFilePath = Results.IncomingFilePath;
	Message->ReportComparisonFilePath = Results.ReportComparisonFilePath;
	Message->ReportApprovedFilePath = Results.ReportApprovedFilePath;
	Message->ReportIncomingFilePath = Results.ReportIncomingFilePath;

	SendMessage(Message, Message->StaticStruct(), TestRequesterAddress);
}

void FAutomationWorkerModule::HandleScreenShotCapturedWithName(const TArray<FColor>& RawImageData, const FAutomationScreenshotData& Data)
{
	HandleScreenShotAndTraceCapturedWithName(RawImageData, TArray<uint8>(), Data);
}

void FAutomationWorkerModule::HandleScreenShotAndTraceCapturedWithName(const TArray<FColor>& RawImageData, const TArray<uint8>& CapturedFrameTrace, const FAutomationScreenshotData& Data)
{
#if WITH_AUTOMATION_TESTS
	TRACE_CPUPROFILER_EVENT_SCOPE(AutomationWorker_ScreenshotCapture);
	LLM_SCOPE_BYNAME(TEXT("AutomationTest/ImageCompare"));
	int32 NewHeight = Data.Height;
	int32 NewWidth = Data.Width;

	TArray64<uint8> CompressedBitmap;
	{
		// The synchronous PNG encode of the captured frame, on the game thread. This is
		// the per-screenshot worker cost (especially visible in the remote/cooked path).
		TRACE_CPUPROFILER_EVENT_SCOPE(AutomationWorker_PNGCompress);
		FImageUtils::PNGCompressImageArray(NewWidth, NewHeight, TArrayView64<const FColor>(RawImageData.GetData(), RawImageData.Num()), CompressedBitmap);
	}

	FAutomationScreenshotMetadata Metadata(Data);
		
	// Send the screen shot if we have a target
	if (TestRequesterAddress.IsValid())
	{
		FAutomationWorkerScreenImage* Message = FMessageEndpoint::MakeMessage<FAutomationWorkerScreenImage>();

		Message->ScreenShotName = Data.ScreenshotPath;
		Message->ScreenImage = CompressedBitmap;
		Message->FrameTrace = CapturedFrameTrace;
		Message->Metadata = Metadata;
		Message->DispatchId = CurrentDispatchId;

		UE_LOGF(LogAutomationWorker, Log, "Sending screenshot %ls to %ls", *Message->ScreenShotName, *TestRequesterAddress.ToString());

		ActiveScreenshotComparisonId = Metadata.Id;

		SendMessage(Message, Message->StaticStruct(), TestRequesterAddress);
	}
	else
	{
		//Save locally
		const bool bTree = true;

		FString LocalFile = AutomationCommon::GetLocalPathForScreenshot(Data.ScreenshotPath);
		FString LocalTraceFile = FPaths::ChangeExtension(LocalFile, TEXT(".rdc"));
		FString DirectoryPath = FPaths::GetPath(LocalFile);

		UE_LOGF(LogAutomationWorker, Log, "Saving screenshot %ls as %ls",*Data.ScreenshotPath, *LocalFile);

		if (!IFileManager::Get().MakeDirectory(*DirectoryPath, bTree))
		{
			UE_LOGF(LogAutomationWorker, Error, "Failed to create directory %ls for incoming screenshot", *DirectoryPath);
			return;
		}

		if (!FFileHelper::SaveArrayToFile(CompressedBitmap, *LocalFile))
		{
			uint32 WriteErrorCode = FPlatformMisc::GetLastError();
			TCHAR WriteErrorBuffer[2048];
			FPlatformMisc::GetSystemErrorMessage(WriteErrorBuffer, 2048, WriteErrorCode);
			UE_LOGF(LogAutomationWorker, Warning, "Fail to save screenshot to %ls. WriteError: %u (%ls)", *LocalFile, WriteErrorCode, WriteErrorBuffer);
			return;
		}

		if (CapturedFrameTrace.Num() > 0)
		{
			if (!FFileHelper::SaveArrayToFile(CapturedFrameTrace, *LocalTraceFile))
			{
				uint32 WriteErrorCode = FPlatformMisc::GetLastError();
				TCHAR WriteErrorBuffer[2048];
				FPlatformMisc::GetSystemErrorMessage(WriteErrorBuffer, 2048, WriteErrorCode);
				UE_LOGF(LogAutomationWorker, Warning, "Failed to save frame trace to %ls. WriteError: %u (%ls)", *LocalTraceFile, WriteErrorCode, WriteErrorBuffer);
			}
		}

		FString Json;
		if ( FJsonObjectConverter::UStructToJsonObjectString(Metadata, Json) )
		{
			FString MetadataPath = FPaths::ChangeExtension(LocalFile, TEXT("json"));
			FFileHelper::SaveStringToFile(Json, *MetadataPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		}
	}
#endif // WITH_AUTOMATION_TESTS
}
#endif

TSet<FName> GetRHIForAutomation()
{
	FString RHI = FApp::GetGraphicsRHI();
#if WITH_ENGINE
	FString FeatureLevel = LexToString(GMaxRHIFeatureLevel);
#else
	FString FeatureLevel = "N/A";
#endif

	if (RHI.IsEmpty())
	{
		RHI = FParse::Param(FCommandLine::Get(), TEXT("nullrhi"))? LexToString(ETEST_RHI_Options::Null) : TEXT("N/A");
	}
	else
	{
		// Remove any extra information in () from RHI string
		int Pos;
		if (RHI.FindChar(*TEXT("("), Pos))
		{
			RHI = RHI.Left(Pos).TrimEnd();
		}
	}

	return TSet<FName> {FName(RHI), FName(FeatureLevel)};
}

bool FAutomationWorkerModule::IsTestExcluded(const FString& InTestToRun, FString* OutReason, bool* OutWarn) const
{
	FName SkipReason;
	UAutomationTestExcludelist* Excludelist = UAutomationTestExcludelist::Get();
	check(nullptr != Excludelist);
	
	static const TSet<FName> RHI = GetRHIForAutomation();
	static const FName Platform = FPlatformProperties::IniPlatformName();
	if (Excludelist->IsTestExcluded(InTestToRun, Platform, RHI, &SkipReason, OutWarn))
	{
		if (OutReason)
		{
			(*OutReason) = (SkipReason.IsNone() ? TEXT("unknown reason") : SkipReason.ToString());
			(*OutReason) += TEXT(" [config]");

			if (const FAutomationTestExcludelistEntry* Entry = Excludelist->GetExcludeTestEntry(InTestToRun))
			{
				if (!Entry->Platforms.IsEmpty())
				{
					(*OutReason) += TEXT(" [");
					(*OutReason) += Platform.ToString();
					(*OutReason) += TEXT("]");
				}

				FString Filename = Excludelist->GetConfigFilenameForEntry(*Entry, Platform);

				if (!Filename.IsEmpty())
				{
					Filename = FPaths::ConvertRelativePathToFull(Filename);
					FPaths::MakePlatformFilename(Filename);
					*OutReason += TEXT(" [");
					*OutReason += Filename;
					// Using of line number 1 as a default value to get it working as a hyperlink
					*OutReason += TEXT("(1)]");
				}
			}
		}

		return true;
	}

	return false;
}

bool FAutomationWorkerModule::TakeRunTestsRequest(const FAutomationWorkerRunTests& Message, const FMessageAddress& ControllerAddress)
{
	// Ids rise per controller: an older one is a late copy of a resolved request, a duplicate of the newest lost the request or its reply.
	if (Message.DispatchId == 0)
	{
		return true;
	}
	// The controller's fence rides on every request too; one covering the test running now stops it before the new request is taken.
	ApplyFence(ControllerAddress, Message.StopThroughDispatchId);
	FControllerRecord& Record = FindOrAddControllerRecord(ControllerAddress);
	if (Record.StopThroughDispatchId != 0 && !IsLaterDispatchId(Message.DispatchId, Record.StopThroughDispatchId))
	{
		UE_LOGF(LogAutomationWorker, Log, "Ignoring RunTests %ls, this controller has stopped its tests since it was issued",
			*Message.BeautifiedTestName);
		return false;
	}
	if (Record.LastDispatchId != 0 && IsLaterDispatchId(Record.LastDispatchId, Message.DispatchId))
	{
		UE_LOGF(LogAutomationWorker, Log, "Ignoring RunTests %ls, older than the newest request from this controller", *Message.BeautifiedTestName);
		return false;
	}
	if (Message.DispatchId == Record.LastDispatchId)
	{
		// Reported in every pong from now on, so the controller knows its re-send got through whatever becomes of it below.
		Record.bLastRequestResent |= Message.bResend;
		if (ControllerAddress == TestRequesterAddress && Message.DispatchId == CurrentDispatchId)
		{
			UE_LOGF(LogAutomationWorker, Log, "Ignoring re-sent RunTests %ls, already running it", *Message.BeautifiedTestName);
			return false;
		}
		if (Record.bHasReply)
		{
			UE_LOGF(LogAutomationWorker, Log, "Answering re-sent RunTests %ls from the reply already sent", *Message.BeautifiedTestName);
			SendMessage(FMessageEndpoint::MakeMessage<FAutomationWorkerRunTestsReply>(Record.Reply), FAutomationWorkerRunTestsReply::StaticStruct(),
				ControllerAddress);
			return false;
		}
		// Answered once, so long ago that the copy was let go: a verdict, rather than a second run the controller did not ask for.
		if (Record.bReplyForgotten)
		{
			const FString LogMessage = FString::Format(TEXT("'{0}' was answered earlier and the reply is no longer held; it is not run again."),
				{ *Message.BeautifiedTestName });
			UE_LOGF(LogAutomationWorker, Warning, "%ls", *LogMessage);
			ReplyWithoutRunning(Message, ControllerAddress, EAutomationState::Fail, EAutomationEventType::Error, LogMessage);
			return false;
		}
		// Neither running nor answered, and not fenced: it ended without a reply some other way, and its controller still waits, so it runs.
	}
	// The newest request from this controller, or the same one taken again; only the word that the re-sent copy arrived is kept for it.
	Record.bLastRequestResent = (Record.LastDispatchId == Message.DispatchId && Record.bLastRequestResent) || Message.bResend;
	Record.LastDispatchId = Message.DispatchId;
	Record.bHasReply = false;
	Record.bTestRan = false;
	Record.bReplyForgotten = false;
	Record.Reply = FAutomationWorkerRunTestsReply();
	Record.ReplyRetentionSeconds = FMath::Max(DefaultReplyRetentionSeconds, static_cast<double>(Message.ReplyHoldSeconds));
	return true;
}

void FAutomationWorkerModule::HandleRunTestsMessage( const FAutomationWorkerRunTests& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context )
{
	UE_LOGF(LogAutomationWorker, Log, "Received RunTests %ls from %ls", *Message.BeautifiedTestName, *Context->GetSender().ToString());

	LLM_SCOPE_BYNAME(TEXT("AutomationTest/Worker"));

	if (!TakeRunTestsRequest(Message, Context->GetSender()))
	{
		return;
	}

	if (IsRunningATest())
	{
		// Reply even to the controller already waiting on us. Returning silently leaves it a test that can never start, reply or time out.
		FString LogMessage = TestRequesterAddress == Context->GetSender()
			? FString::Format(TEXT("Worker is already running test '{0}'. '{1}' won't be run."),
				{ *BeautifiedTestName, *Message.BeautifiedTestName })
			: FString::Format(TEXT("Worker is already running test '{0}' from {1}. '{2}' won't be run."),
				{ *BeautifiedTestName, *TestRequesterAddress.ToString(), *Message.BeautifiedTestName });
		UE_LOGF(LogAutomationWorker, Warning, "%ls", *LogMessage);

		// Let the sender know it won't happen
		ReplyWithoutRunning(Message, Context->GetSender(), EAutomationState::Skipped, EAutomationEventType::Error, LogMessage);

		return;
	}

	// Check if a registered executor owns this test. Executors own their own discovery
	// and may report tests that aren't in the singleton map, so check this before
	// CanRunTestInEnvironment (which rejects anything not in the map).
	TSharedPtr<IAutomationTestExecutor> Executor = FAutomationTestFramework::Get().FindExecutorFor(Message.FullTestPath);
	if (Executor.IsValid())
	{
		ExecutionCount = Message.ExecutionCount;
		CurrentDispatchId = Message.DispatchId;
		TestName = Message.TestName;
		BeautifiedTestName = Message.BeautifiedTestName;
		FullTestPath = Message.FullTestPath;
		bSendAnalytics = Message.bSendAnalytics;
		bPruneLogsOnSuccess = Message.bPruneLogsOnSuccess;
		TestRequesterAddress = Context->GetSender();
		ActiveScreenshotComparisonId = FGuid();

		bExecuteNextNetworkCommand = true;
		bExecutingNetworkCommandResults = false;

		TriggerSectionNotifications();

		// Unlike StartTestByName below there is nothing to check here: the executor reports completion asynchronously, so an executor that
		// accepts a test and never completes it is indistinguishable from a slow one, and every pong will truthfully say we are running it.
		GIsAutomationTesting = true;
		CurrentExecutor = Executor;
		CurrentExecutorOwner = Context->GetSender();
		CurrentExecutorDispatchId = Message.DispatchId;
		Executor->ExecuteTest(Message.FullTestPath,
			FOnExecutorTestComplete::CreateRaw(this, &FAutomationWorkerModule::OnExecutorTestComplete));
		return;
	}

	// Do we need to skip the test
	FString SkipReason;
	bool bWarn(false);
	FAutomationTestFramework& AutomationTestFramework = FAutomationTestFramework::Get();
	if (!AutomationTestFramework.CanRunTestInEnvironment(Message.TestName, &SkipReason, &bWarn)
		|| IsTestExcluded(Message.FullTestPath, &SkipReason, &bWarn))
	{
		FString SkippingMessage = FString::Format(TEXT("Test Skipped. Name={{0}} Reason={{1}} Path={{2}}"),
			{ *Message.BeautifiedTestName, *SkipReason, *Message.FullTestPath });

		if (bWarn)
		{
			UE_LOGF(LogAutomationWorker, Warning, "%ls", *SkippingMessage);
		}
		else
		{
			UE_LOGF(LogAutomationWorker, Display, "%ls", *SkippingMessage);
		}

		ReplyWithoutRunning(Message, Context->GetSender(), EAutomationState::Skipped, EAutomationEventType::Info,
			FString::Printf(TEXT("Skipping test: %s"), *SkipReason));

		return;
	}

	ExecutionCount = Message.ExecutionCount;
	CurrentDispatchId = Message.DispatchId;
	TestName = Message.TestName;
	BeautifiedTestName = Message.BeautifiedTestName;
	FullTestPath = Message.FullTestPath;
	bSendAnalytics = Message.bSendAnalytics;
	bPruneLogsOnSuccess = Message.bPruneLogsOnSuccess;
	TestRequesterAddress = Context->GetSender();
	ActiveScreenshotComparisonId = FGuid();

	// Always allow the first network command to execute
	bExecuteNextNetworkCommand = true;

	// We are not executing network command sub-commands right now
	bExecutingNetworkCommandResults = false;

	// Track active section
	TriggerSectionNotifications();

	// Non-executor test dispatched — release any previous executor so it can drop its state
	if (CurrentExecutor.IsValid())
	{
		CurrentExecutor->Cleanup();
		CurrentExecutor.Reset();
	}

	FAutomationTestFramework::Get().StartTestByName(Message.TestName, Message.RoleIndex, Message.FullTestPath);

	// StartTestByName reports nothing back and bails on a name it cannot resolve, so GIsAutomationTesting is what says whether it took.
	// Left set, the state above makes ReportTestComplete a permanent no-op and this worker refuses every later request.
	if (!GIsAutomationTesting)
	{
		FString LogMessage = FString::Format(TEXT("Test '{0}' did not start and will be reported as failed."), { *Message.BeautifiedTestName });
		UE_LOGF(LogAutomationWorker, Warning, "%ls", *LogMessage);

		// Deliver this the way a completed test does. A local run is waiting on the delegate and never receives a reply message, and
		// ResetTestState below unbinds it, so sending only a message would lose the failure entirely.
		if (StopTestEvent.IsBound())
		{
			FAutomationTestExecutionInfo ExecutionInfo;
			ExecutionInfo.AddEvent(FAutomationEvent(EAutomationEventType::Error, LogMessage));
			StopTestEvent.Execute(false, Message.TestName, ExecutionInfo);
		}
		else
		{
			ReplyWithoutRunning(Message, Context->GetSender(), EAutomationState::Fail, EAutomationEventType::Error, LogMessage);
		}

		ResetTestState();
	}
}

void FAutomationWorkerModule::TriggerSectionNotifications()
{
	if (FullTestPath.IsEmpty())
	{
		// Unwind
		if (!ActiveSection.IsEmpty())
		{
			if (FAutomationTestFramework::Get().IsAnyOnLeavingTestSectionBound())
			{
				FAutomationTestFramework::Get().TriggerOnLeavingTestSection(ActiveSection);
				int32 Pos;
				while (ActiveSection.FindLastChar('.', Pos))
				{
					ActiveSection.LeftInline(Pos);
					FAutomationTestFramework::Get().TriggerOnLeavingTestSection(ActiveSection);
				}
			}
			ActiveSection.Empty();
		}
		return;
	}

	if (!FAutomationTestFramework::Get().IsAnyOnEnteringTestSectionBound()
		&& !FAutomationTestFramework::Get().IsAnyOnLeavingTestSectionBound())
	{
		return;
	}

	// Gather nesting sections
	TArray<FString> NestingSections;
	{
		int32 Pos;
		FString Section = FullTestPath;
		while (Section.FindLastChar('.', Pos))
		{
			Section.LeftInline(Pos);
			if (ActiveSection.IsEmpty() || !ActiveSection.StartsWith(Section))
			{
				NestingSections.Add(Section);
			}
			else
			{
				break;
			}
		}
	}

	if (NestingSections.Num() > 0)
	{
		// Notify leaving sections
		if (!ActiveSection.IsEmpty() && FAutomationTestFramework::Get().IsAnyOnLeavingTestSectionBound())
		{
			const FString TargetSection = NestingSections[0];
			int32 Pos;
			while (!TargetSection.StartsWith(ActiveSection) && ActiveSection.FindLastChar('.', Pos))
			{
				FAutomationTestFramework::Get().TriggerOnLeavingTestSection(ActiveSection);
				ActiveSection.LeftInline(Pos);
			}
		}

		// Notify entering sections
		ActiveSection = NestingSections[0];
		if (FAutomationTestFramework::Get().IsAnyOnEnteringTestSectionBound())
		{
			Algo::Reverse(NestingSections);
			for (const FString& Section : NestingSections)
			{
				FAutomationTestFramework::Get().TriggerOnEnteringTestSection(Section);
			}
		}
	}
}

void FAutomationWorkerModule::HandleStopTestsMessage(const FAutomationWorkerStopTests& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context)
{
	UE_LOGF(LogAutomationWorker, Log, "Received StopTests from %ls", *Context->GetSender().ToString());

	if (Message.bOnlyOwnRequests)
	{
		// Only the sender's own requests up to its fence; zero means it issued none. When its run is over, an idle executor kept from its own
		// last test is released as an unscoped stop releases it; mid-run, and for another controller's, the executor's suite stays warm.
		ApplyFence(Context->GetSender(), Message.StopThroughDispatchId);
		if (Message.bEndOfRun && !IsRunningATest() && CurrentExecutor.IsValid() && CurrentExecutorOwner == Context->GetSender()
			&& CurrentExecutorDispatchId != 0 && !IsLaterDispatchId(CurrentExecutorDispatchId, Message.StopThroughDispatchId))
		{
			StopRunningTest();
		}
		return;
	}

	// An older controller's StopTests is unscoped.
	StopRunningTest();
}

void FAutomationWorkerModule::ApplyFence(const FMessageAddress& ControllerAddress, uint32 ThroughDispatchId)
{
	if (ThroughDispatchId == 0)
	{
		return;
	}
	uint32& Fence = FindOrAddControllerRecord(ControllerAddress).StopThroughDispatchId;
	if (Fence == 0 || IsLaterDispatchId(ThroughDispatchId, Fence))
	{
		Fence = ThroughDispatchId;
	}
	// Only a request of the sender's that the fence covers is stopped; a newer one of its own and any other controller's are left alone.
	if (IsRunningATest() && TestRequesterAddress == ControllerAddress && CurrentDispatchId != 0
		&& !IsLaterDispatchId(CurrentDispatchId, ThroughDispatchId))
	{
		UE_LOGF(LogAutomationWorker, Log, "Stopping %ls, which its controller has given up on", *BeautifiedTestName);
		StopRunningTest();
	}
}

void FAutomationWorkerModule::StopRunningTest()
{
	if (CurrentExecutor.IsValid())
	{
		CurrentExecutor->Cleanup();
		CurrentExecutor.Reset();
		CurrentExecutorOwner.Invalidate();
		CurrentExecutorDispatchId = 0;
		ResetTestState();
		GIsAutomationTesting = false;
		return;
	}

	if (GIsAutomationTesting)
	{
		FAutomationTestFramework::Get().DequeueAllCommands();
	}
	ReportTestComplete();
}


//dispatches analytics events to the data collector
void FAutomationWorkerModule::SendAnalyticsEvents(TArray<FString>& InAnalyticsItems)
{
	for (int32 i = 0; i < InAnalyticsItems.Num(); ++i)
	{
		FString EventString = InAnalyticsItems[i];
		if( EventString.EndsWith( TEXT( ",PERF" ) ) )
		{
			// Chop the ",PERF" off the end
			EventString.LeftInline( EventString.Len() - 5, EAllowShrinking::No);

			FAutomationPerformanceSnapshot PerfSnapshot;
			PerfSnapshot.FromCommaDelimitedString( EventString );
			
			RecordPerformanceAnalytics( PerfSnapshot );
		}
	}
}

void FAutomationWorkerModule::HandleTelemetryData(const FString& StorageName, const FString& InTestName, const TArray<FAutomationTelemetryData>& InItems)
{
	FAutomationWorkerTelemetryData* Message = FMessageEndpoint::MakeMessage<FAutomationWorkerTelemetryData>();

	Message->Storage = StorageName;
	Message->Platform = FPlatformProperties::PlatformName();
	Message->Configuration = LexToString(FApp::GetBuildConfiguration());
	Message->TestName = InTestName;
	for (const FAutomationTelemetryData& Item : InItems)
	{
		Message->Items.Add(FAutomationWorkerTelemetryItem(Item));
	}

	UE_LOGF(LogAutomationWorker, Log, "Sending Telemetry Data for %ls", *Message->TestName);

	SendMessage(Message, Message->StaticStruct(), TestRequesterAddress);
}

void FAutomationWorkerModule::RecordPerformanceAnalytics( const FAutomationPerformanceSnapshot& PerfSnapshot )
{
	// @todo: Pass in additional performance capture data from incoming FAutomationPerformanceSnapshot!

	FAutomationAnalytics::FireEvent_FPSCapture(PerfSnapshot);
}

#undef LOCTEXT_NAMESPACE
