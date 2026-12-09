// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Async/Mutex.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "NavigationPolygonRecordingMessages.h"
#include "RewindDebuggerRuntimeInterface/IRewindDebuggerRuntimeExtension.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#include <atomic>

namespace UE::Trace
{
	class FChannel;
}

namespace UE::Navigation
{
	struct FPolygonRecordingIdentity
	{
		FGuid SessionId;
		FGuid InstanceId;
	};

	struct FPolygonRecordingChannel
	{
		bool bAvailable = false;
		bool bEnabled = false;
	};

	/** Operations run under the control lock and must not access navigation objects or call back into the controller. */
	struct FPolygonRecordingOperations
	{
		/** Supplied runtimes can retain a process identity independently of application IDs. */
		FGuid RuntimeId;
		TFunction<FPolygonRecordingIdentity()> GetIdentity;
		TFunction<FPolygonRecordingChannel()> ReadChannel;
		TFunction<void(bool)> ToggleChannel;
		TFunction<void()> CloseViewerWindows;
		TFunction<void()> ClearEditorViewpoints;
		TFunction<void(int32, int32)> ApplyRecordingLimits;
		TFunction<void()> ClearRecordingLimits;
		bool bRecordingSupported = false;
	};

	struct FPolygonRecordingPublication
	{
		FNavigationPolygonRecordingStatusMessage Status;
		uint64 Generation = 0;
		bool bValid = false;
		bool bRefreshStoppedChannel = false;
	};

	enum class EPolygonRecordingChannelOwner : uint8
	{
		Extension,
		Rewind
	};

	enum class EPolygonRecordingStart : uint8
	{
		Initial,
		Retry
	};

	/** Preserves an armed preference and endpoint identity without retaining an allocated controller. */
	struct FPolygonRecordingControlState
	{
		enum class EPhase : uint8
		{
			Idle,
			Starting,
			Started
		};

		FPolygonRecordingIdentity Identity;
		FGuid RuntimeId;
		FGuid MutationRequestId;
		TMap<FGuid, uint64> MutationSequences;
		uint64 ControlEpoch = 0;
		uint64 StateRevision = 0;
		uint64 Generation = 1;
		uint64 EndpointGeneration = 0;
		EPhase Phase = EPhase::Idle;
		bool bHasMutation = false;
		bool bDefaultApplied = false;
		bool bDesiredEnabled = false;
		bool bHasRecordingLimits = false;
		bool bPreserveChannelOnStartRetry = false;
		int32 PolygonWindowTiles = 5;
		int32 PolygonBytesPerSecond = 262144;
		bool bShutdown = false;
#if WITH_NAVIGATION_INSIGHTS_REWIND
		TWeakPtr<TraceBasedDebuggers::FRemoteSessionsManager> Manager;
#endif
	};

	/** Fixed trace/control state shared by the extension and asynchronous callbacks. */
	class FNavigationPolygonRecordingControl : private FPolygonRecordingControlState
	{
	public:
		FNavigationPolygonRecordingControl();
		explicit FNavigationPolygonRecordingControl(FPolygonRecordingOperations InOperations);

		FPolygonRecordingPublication HandleRequest(
			const FNavigationPolygonRecordingRequestMessage& Request, uint64 ExpectedEndpoint);
		FPolygonRecordingPublication HandleLocalRequest(const FNavigationPolygonRecordingRequestMessage& Request);
		/**
		 * Keeps the editor viewpoint when it names this runtime while Rewind records with the polygon channel on.
		 * Viewpoints change no control state; every stop, reset or polygon disable drops the kept viewpoints.
		 */
		bool KeepViewpoint(const FNavigationPolygonRecordingViewpointMessage& Viewpoint, uint64 ExpectedEndpoint, double Now);
		bool KeepLocalViewpoint(const FNavigationPolygonRecordingViewpointMessage& Viewpoint, double Now);
		FPolygonRecordingPublication Clear();
		FPolygonRecordingPublication RecordingStarted(EPolygonRecordingStart Start = EPolygonRecordingStart::Initial);
		FPolygonRecordingPublication RecordingStopped(
			EPolygonRecordingChannelOwner ChannelOwner = EPolygonRecordingChannelOwner::Extension);
		FPolygonRecordingPublication DisableForKillSwitch();
		uint64 ReplaceEndpoint();
		FPolygonRecordingPublication EndpointReady();
		bool IsPublicationCurrent(const FPolygonRecordingPublication& Publication);
		void Shutdown(EPolygonRecordingChannelOwner ChannelOwner = EPolygonRecordingChannelOwner::Extension);

#if WITH_NAVIGATION_INSIGHTS_REWIND
		void SetManager(const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager>& InManager);
		TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> GetPublicationManager(
			const FPolygonRecordingPublication& Publication);
#endif

	private:
		friend class FNavigationPolygonRecordingExtension;
		FPolygonRecordingControlState SaveState();
		void RestoreState(const FPolygonRecordingControlState& State);

		bool RefreshIdentity(EPolygonRecordingChannelOwner ChannelOwner = EPolygonRecordingChannelOwner::Extension);
		FPolygonRecordingPublication HandleRequestLocked(
			const FNavigationPolygonRecordingRequestMessage& Request, bool bAllowSessionBootstrap);
		bool KeepViewpointLocked(const FNavigationPolygonRecordingViewpointMessage& Viewpoint, double Now);
		bool IsPublicationCurrentLocked(const FPolygonRecordingPublication& Publication) const;
		void ResetPreference(EPolygonRecordingChannelOwner ChannelOwner = EPolygonRecordingChannelOwner::Extension);
		void ApplyChannel(bool bEnabled);
		void ApplyRecordingLimits(bool bEnabled);
		FPolygonRecordingPublication Snapshot(const FGuid& RequestId);
		void RefreshStoppedPublication(FPolygonRecordingPublication& Publication);

		UE::FMutex ControlLock;
		FPolygonRecordingOperations Operations;
	};

	/** Registered once at normal module startup, before Rewind constructs its supplied endpoint. */
	class FNavigationPolygonRecordingExtension : public IRewindDebuggerRuntimeExtension
	{
	public:
		/** Identifies the module-owned local control independently of remote endpoint initialization. */
		static const FName LocalControlFeatureName;

		explicit FNavigationPolygonRecordingExtension(
			EPolygonRecordingChannelOwner InChannelOwner = EPolygonRecordingChannelOwner::Extension,
			TFunction<bool()> InIsRecording = {});
		virtual ~FNavigationPolygonRecordingExtension() override;
		explicit FNavigationPolygonRecordingExtension(
			TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> InControl,
			EPolygonRecordingChannelOwner InChannelOwner = EPolygonRecordingChannelOwner::Extension);
		virtual void Clear() override;
		virtual void RecordingStarted() override;
		virtual void RecordingStopped() override;
		void Shutdown();
		FNavigationPolygonRecordingStatusMessage ApplyLocalRequest(
			const FNavigationPolygonRecordingRequestMessage& Request);
		bool ApplyLocalViewpoint(const FNavigationPolygonRecordingViewpointMessage& Viewpoint);
		void ReleaseIdleControl();
		/** Disables channels enabled by Navigation Insights extensions when ai.debug.nav.Insights.Enabled becomes 0. */
		static void DisableAllOwnedChannels();
#if WITH_DEV_AUTOMATION_TESTS
		bool HasAllocatedControl();
#endif

#if WITH_NAVIGATION_INSIGHTS_REWIND
		virtual void RegisterMessageHandlers(
			const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager>& InManager,
			FMessageEndpointBuilder& Builder) override;
		virtual void RegisterMessageTypes(
			const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager>& InManager,
			FMessageEndpoint& Endpoint) override;
#endif

	private:
		static void Publish(
			const TSharedPtr<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>& Control,
			const FPolygonRecordingPublication& Publication, uint64 ExtensionId);
		/** Runs under the lifetime lock; operations must not invoke external callbacks. */
		static bool WithExtension(uint64 ExtensionId,
			TFunctionRef<void(FNavigationPolygonRecordingExtension&)> Operation);
		static TSharedPtr<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> GetControlForExtension(uint64 ExtensionId);
		bool IsPublicationCurrent(const FPolygonRecordingPublication& Publication);
		TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> GetControlLocked();

		void StartRecording(uint64 Revision);
		bool EnableNavigationChannelsLocked();
		bool RetryRecordingChannels(uint64 Revision, int32 Attempt);
		void RestoreNavigationChannelsLocked();
		struct FRecordingChannelState
		{
			const TCHAR* Name;
			Trace::FChannel* Channel = nullptr;
			bool bOriginalEnabled = false;
			bool bHasOriginalState = false;
			bool bNavigationOwned = false;
		};
		FRecordingChannelState RecordingChannels[5] =
		{
			{TEXT("Object"), nullptr, false, false, false},
			{TEXT("ObjectProperties"), nullptr, false, false, false},
			{TEXT("Frame"), nullptr, false, false, false},
			{TEXT("NavigationEvents"), nullptr, false, false, true},
			{TEXT("NavigationPathfinding"), nullptr, false, false, true}
		};
		std::atomic<uint64> StartRevision{0};
		bool bChannelsResendRequested = false;
		uint64 DirtyDebugRecordingGeneration = 0;
		EPolygonRecordingChannelOwner ChannelOwner;
		TFunction<bool()> IsRecording;
		UE::FMutex ExtensionLock;
		TSharedPtr<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> Control;
		FPolygonRecordingControlState SavedState;
		uint64 ExtensionId = 0;
		FNavigationPolygonRecordingExtension* NextExtension = nullptr;
		bool bHasSavedState = false;
	};
}

namespace UE::NavigationInsights::Private
{
	FNavigationPolygonRecordingStatusMessage ApplyPolygonRecordingRequestToExtension(
		const FNavigationPolygonRecordingRequestMessage& Request,
		UE::Navigation::FNavigationPolygonRecordingExtension* Extension);
}
