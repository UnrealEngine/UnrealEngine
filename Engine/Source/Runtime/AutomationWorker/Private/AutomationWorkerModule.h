// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "IMessageContext.h"
#include "Misc/AutomationTest.h"

#include "IAutomationWorkerModule.h"
#include "AutomationWorkerMessages.h"
#include "Containers/Map.h"

class FMessageEndpoint;

struct FMessageAddress;


/**
 * Implements the Automation Worker module.
 */
class FAutomationWorkerModule
	: public IAutomationWorkerModule
{
public:

	//~ IModuleInterface interface

	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
	virtual bool SupportsDynamicReloading() override;

public:

	//~ IAutomationWorkerModule interface

	AUTORTFM_DISABLE virtual void Tick() override;

protected:

	/** Execute all latent commands and when complete send results message back to the automation controller. */
	AUTORTFM_DISABLE bool ExecuteLatentCommands();

	/** Execute all network commands and when complete send results message back to the automation controller. */
	AUTORTFM_DISABLE bool ExecuteNetworkCommands();

	/** Initializes the automation worker. */
	void Initialize();

	/** Network phase is complete (if there were any network commands).  Send ping back to the controller. */
	void ReportNetworkCommandComplete();

	/** Test is complete. Send results back to controller. */
	AUTORTFM_DISABLE void ReportTestComplete();

	/** 
	 * Send a list of all the tests supported by the worker
	 *
	 * @param ControllerAddress The message address of the controller that requested the tests.
	 */
	void SendTests(const FMessageAddress& ControllerAddress);

	/**
	 * Send a message in an unified way with passing correct Instance Id into the message we are going to send.
	 * 
	 * @param Message The message to be sent.
	 * @param TypeInfo The type information about the message to be sent.
	 * @param ControllerAddress The message address of the receiver.
	 */
	void SendMessage(FAutomationWorkerMessageBase* Message, UScriptStruct* TypeInfo, const FMessageAddress& ControllerAddress);

private:

	/** Handles FAutomationWorkerFindWorkers messages. */
	void HandleFindWorkersMessage(const FAutomationWorkerFindWorkers& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Deferred handler for sending "find worker" response in case the asset registry isn't loaded yet. */
	void SendWorkerFound(const FMessageAddress& ControllerAddress);

	/** Handles message endpoint shutdowns. */
	void HandleMessageEndpointShutdown();

	/** Handles FAutomationWorkerNextNetworkCommandReply messages. */
	void HandleNextNetworkCommandReplyMessage(const FAutomationWorkerNextNetworkCommandReply& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles FAutomationWorkerPing messages. */
	AUTORTFM_DISABLE void HandlePingMessage(const FAutomationWorkerPing& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles FAutomationWorkerStartTestSession messages. */
	void HandleStartTestSession(const FAutomationWorkerStartTestSession& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles FAutomationWorkerStopTestSession messages. */
	AUTORTFM_DISABLE void HandleStopTestSession(const FAutomationWorkerStopTestSession& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles FAutomationWorkerRequestTests messages. */
	void HandleRequestTestsMessage(const FAutomationWorkerRequestTests& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles FAutomationWorkerRunTests messages. */
	AUTORTFM_DISABLE void HandleRunTestsMessage(const FAutomationWorkerRunTests& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles FAutomationWorkerStopTests messages. */
	AUTORTFM_DISABLE void HandleStopTestsMessage(const struct FAutomationWorkerStopTests& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles FAutomationWorkerImageComparisonResults messages. */
	void HandleScreenShotCompared(const FAutomationWorkerImageComparisonResults& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles FAutomationWorkerTestDataResponse messages. */
	void HandleTestDataRetrieved(const FAutomationWorkerTestDataResponse& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Handles FAutomationWorkerPerformanceDataResponse messages. */
	void HandlePerformanceDataRetrieved(const FAutomationWorkerPerformanceDataResponse& Message, const TSharedRef<IMessageContext, ESPMode::ThreadSafe>& Context);

	/** Dispatches telemetry data to data collector */
	void HandleTelemetryData(const FString& StorageName, const FString& InTestName, const TArray<FAutomationTelemetryData>& InItems);

	/** Handles FAutomationTestFramework PreTestingEvents. */
	void HandlePreTestingEvent();

	/** Handles FAutomationTestFramework PostTestingEvents. */
	void HandlePostTestingEvent();

#if WITH_ENGINE
	/** Invoked when we have screen shot to send. */
	void HandleScreenShotCapturedWithName(const TArray<FColor>& RawImageData, const FAutomationScreenshotData& Data);

	/** Invoked when we have screen shot and frame trace to send. */
	void HandleScreenShotAndTraceCapturedWithName(const TArray<FColor>& RawImageData, const TArray<uint8>& CapturedFrameTrace, const FAutomationScreenshotData& Data);

	/** Invoked when we have a screenshot comparison result to send. */
	void HandleScreenShotComparisonReport(const FAutomationScreenshotCompareResults& Results);
#endif

	/** Dispatches analytics events to the data collector. */
	void SendAnalyticsEvents(TArray<FString>& InAnalyticsItems);

	/** Helper for Performance Capture Analytics. */
	void RecordPerformanceAnalytics(const FAutomationPerformanceSnapshot& PerfSnapshot);

	/** Checks whether the test is in exclusion list. */
	bool IsTestExcluded(const FString& InTestToRun, FString* OutReason, bool* OutWarn) const;

	/** Trigger Notifications when entering and leaving section */
	void TriggerSectionNotifications();

private:

	/** The collection of test data we are to send to a controller. */
	TArray<FAutomationTestInfo> TestInfo;

private:

	/** Holds the messaging endpoint. */
	TSharedPtr<FMessageEndpoint, ESPMode::ThreadSafe> MessageEndpoint;

	/** Message address of the controller sending the test request. */
	FMessageAddress TestRequesterAddress;

	/** Identifier for the controller to know if the results should be discarded or not. */
	uint32 ExecutionCount;

	/** DispatchId of the request being run, echoed on the reply and reported in each pong. */
	uint32 CurrentDispatchId = 0;

	/** How long a reply is held for a silent controller, unless its request asked for longer. */
	static constexpr double DefaultReplyRetentionSeconds = 3600.0;

	struct FControllerRecord
	{
		/** The newest request this controller sent; an older id arriving later is a late copy of one already resolved. */
		uint32 LastDispatchId = 0;
		/** The re-sent copy of the newest request arrived, whichever copy came first. Reported in pongs. */
		bool bLastRequestResent = false;
		bool bHasReply = false;
		bool bTestRan = false;
		/** The reply was let go after the retention; a copy of the request arriving now is answered with a failure, not run again. */
		bool bReplyForgotten = false;
		FAutomationWorkerRunTestsReply Reply;
		/** How long the reply is held once the controller falls silent: DefaultReplyRetentionSeconds, or the hold its request asked for. */
		double ReplyRetentionSeconds = DefaultReplyRetentionSeconds;
		/** This controller's fence, from its last StopTests; a copy of any request up to it that arrives later is ignored. */
		uint32 StopThroughDispatchId = 0;
		double LastHeardSeconds = 0.0;
	};

	/** Per controller address, kept for the worker's lifetime and never dropped by count or time: a copy of a request can arrive however late. */
	TMap<FMessageAddress, FControllerRecord> Controllers;

	/** The record of a controller that sent a request or is being replied to, created or found and stamped with the time. */
	FControllerRecord& FindOrAddControllerRecord(const FMessageAddress& ControllerAddress);

	/** Lets go of the replies held for controllers silent for longer than their retention. */
	void ForgetSilentReplies(double Now);

	/** Time of the next pass of ForgetSilentReplies. */
	double NextForgetSeconds = 0.0;

	/** Records a controller's fence, never lowering it, and stops a running request of its that the fence covers. */
	AUTORTFM_DISABLE void ApplyFence(const FMessageAddress& ControllerAddress, uint32 ThroughDispatchId);

	/** Stops whatever runs: the executor's test, or the framework's. The whole of an older controller's StopTests. */
	AUTORTFM_DISABLE void StopRunningTest();

	/** A request is being run, the executor's or the framework's; ResetTestState clears it with the rest. */
	bool IsRunningATest() const { return TestRequesterAddress.IsValid(); }

	/** Takes a request's id against its controller's record: false when the request is ignored or answered without running. */
	AUTORTFM_DISABLE bool TakeRunTestsRequest(const FAutomationWorkerRunTests& Message, const FMessageAddress& ControllerAddress);

	/** Answers a request this worker will not run, with the state and the one entry that say why. */
	void ReplyWithoutRunning(const FAutomationWorkerRunTests& Message, const FMessageAddress& ControllerAddress, EAutomationState State,
		EAutomationEventType EventType, const FString& Text);

	/** Execute one of the tests by request of the controller. */
	FString TestName;

	/** Beautified name of the test */
	FString BeautifiedTestName;

	/** Full path of the test */
	FString FullTestPath;

	/** Whether to send analytics events to the backend - sent from controller */
	bool bSendAnalytics;

	/** Whether to prune log events from test report on success */
	bool bPruneLogsOnSuccess;

	/** Whether the controller has requested that the network command should execute */
	bool bExecuteNextNetworkCommand;

	/** Whether we are processing sub-commands of a network command */
	bool bExecutingNetworkCommandResults;

	/** Delegate to fire when the test is complete */
	FStopTestEvent StopTestEvent;

	/** Tag for the device on which the worker is running */
	FString DeviceTag;

	/** Tracking of active section */
	FString ActiveSection;

	/** Tracking of the active screenshot comparison ID **/
	FGuid ActiveScreenshotComparisonId;

	/** Current or most-recent executor. Cleanup() is called on non-executor dispatch, stop, or all-complete. */
	TSharedPtr<IAutomationTestExecutor> CurrentExecutor;

	/** The controller and request CurrentExecutor last ran, so a scoped stop releases an idle executor only for its own, covered request. */
	FMessageAddress CurrentExecutorOwner;
	uint32 CurrentExecutorDispatchId = 0;

	void SendTestResultReply(bool bSuccess, const FAutomationTestExecutionInfo& ExecutionInfo);
	void SendRunTestsReply(FAutomationWorkerRunTestsReply* Reply, const FMessageAddress& ControllerAddress, bool bTestRan);
	void ResetTestState();
	void OnExecutorTestComplete(const FString& InFullTestPath, const FAutomationTestExecutionInfo& Results);
	void OnAllAutomationTestsComplete();
};
