// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NavigationPolygonRecordingControl.h"
#include "NavigationPathfindingTrace.h"

#include "Async/Async.h"
#include "AutoRTFM.h"
#include "Containers/Array.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "Features/IModularFeatures.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Misc/App.h"
#include "Misc/CString.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopeLock.h"
#include "NavigationInsightsRuntimePrivate.h"
#include "NavigationPolygonRecordingLocalControl.h"
#include "NavMesh/NavigationTileDebug.h"
#include "ObjectTraceDefines.h"
#include "ObjectPropertyTrace.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/Trace.h"
#include "Trace/Detail/Channel.h"

#include <atomic>

#if WITH_NAVIGATION_INSIGHTS_REWIND
#include "MessageEndpoint.h"
#include "MessageEndpointBuilder.h"
#include "RemoteSessionsManager.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogNavigationRecordingStartup, Log, All);

namespace UE::Navigation
{
	static TAutoConsoleVariable<int32> CVarRecordPolygonsByDefault(
		TEXT("ai.debug.nav.Recording.RecordPolygonsByDefault"),
		1,
		TEXT("Start Navigation Insights recordings with polygon tile recording enabled when no explicit UI override is set (0 disables, 1 enables)."),
		ECVF_Default);

	static bool ShouldRecordPolygonsByDefault()
	{
		return IsNavigationInsightsEnabled() && CVarRecordPolygonsByDefault.GetValueOnAnyThread() != 0;
	}

	static FGuid GetPolygonRecordingRuntimeId()
	{
		static const FGuid RuntimeId = FGuid::NewGuid();
		return RuntimeId;
	}

	const FName FNavigationPolygonRecordingExtension::LocalControlFeatureName("NavigationPolygonRecordingLocalControl");

	namespace
	{
		std::atomic<uint64> NextExtensionId{1};
		// Supplied endpoints need lifetime lookup without modular-feature registration or heap storage.
		UE::FMutex ExtensionsLock;
		FNavigationPolygonRecordingExtension* FirstExtension = nullptr;

		FPolygonRecordingOperations MakeChannelOperations()
		{
			FPolygonRecordingOperations Operations;
			Operations.GetIdentity = []()
			{
				return FPolygonRecordingIdentity{FApp::GetSessionId(), FApp::GetInstanceId()};
			};
			Operations.ReadChannel = []()
			{
				FPolygonRecordingChannel Channel;
#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
				if (UE::Trace::IsChannel(TEXT("NavigationTiles")))
				{
					UE::Trace::EnumerateChannels(
						[](const UE::Trace::FChannelInfo& Info, void* User)
						{
							if (FCStringAnsi::Strcmp(Info.Name, "NavigationTilesChannel") == 0)
							{
								FPolygonRecordingChannel& Result = *static_cast<FPolygonRecordingChannel*>(User);
								Result.bAvailable = true;
								Result.bEnabled = Info.bIsEnabled;

								return false;
							}

							return true;
						}, &Channel);
				}
#endif
				return Channel;
			};
			Operations.ToggleChannel = [](bool bEnabled)
			{
#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
				UE::Trace::ToggleChannel(TEXT("NavigationTiles"), bEnabled);
#endif
			};
			Operations.CloseViewerWindows = CloseNavigationViewerWindows;
			Operations.ClearEditorViewpoints = ClearNavigationEditorViewpoints;
			Operations.ApplyRecordingLimits = SetNavigationTileRecordingLimits;
			Operations.ClearRecordingLimits = ClearNavigationTileRecordingLimits;
#if WITH_RECAST && (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
			Operations.bRecordingSupported = true;
#endif
			return Operations;
		}
	}

	FNavigationPolygonRecordingControl::FNavigationPolygonRecordingControl()
		: FNavigationPolygonRecordingControl(MakeChannelOperations())
	{
	}

	FNavigationPolygonRecordingControl::FNavigationPolygonRecordingControl(
		FPolygonRecordingOperations InOperations)
		: Operations(MoveTemp(InOperations))
	{
		Identity = Operations.GetIdentity();
		RuntimeId = Operations.RuntimeId.IsValid() ? Operations.RuntimeId : GetPolygonRecordingRuntimeId();
	}

	FPolygonRecordingControlState FNavigationPolygonRecordingControl::SaveState()
	{
		UE::TScopeLock Lock(ControlLock);

		return *this;
	}

	void FNavigationPolygonRecordingControl::RestoreState(const FPolygonRecordingControlState& State)
	{
		UE::TScopeLock Lock(ControlLock);
		static_cast<FPolygonRecordingControlState&>(*this) = State;
	}

	void FNavigationPolygonRecordingControl::ApplyRecordingLimits(bool bEnabled)
	{
		if (bEnabled && bHasRecordingLimits && Operations.ApplyRecordingLimits)
		{
			Operations.ApplyRecordingLimits(PolygonWindowTiles, PolygonBytesPerSecond);
		}
		else if (Operations.ClearRecordingLimits)
		{
			Operations.ClearRecordingLimits();
		}
	}

	void FNavigationPolygonRecordingControl::ApplyChannel(bool bEnabled)
	{
		const bool bEffectiveEnabled = bEnabled && IsNavigationInsightsEnabled();
		ApplyRecordingLimits(bEffectiveEnabled);
		if (Operations.bRecordingSupported && Operations.ReadChannel().bAvailable)
		{
			Operations.ToggleChannel(bEffectiveEnabled);
		}
	}

	void FNavigationPolygonRecordingControl::ResetPreference(EPolygonRecordingChannelOwner ChannelOwner)
	{
		if (bHasMutation || bDefaultApplied)
		{
			Operations.CloseViewerWindows();
			if (ChannelOwner == EPolygonRecordingChannelOwner::Rewind)
			{
				ApplyRecordingLimits(false);
			}
			else
			{
				ApplyChannel(false);
			}
		}
		else if (bHasRecordingLimits)
		{
			ApplyRecordingLimits(false);
		}

		bHasMutation = false;
		bDefaultApplied = false;
		bDesiredEnabled = false;
		bHasRecordingLimits = false;
		bPreserveChannelOnStartRetry = false;
		MutationRequestId.Invalidate();
		++Generation;
		Operations.ClearEditorViewpoints();
	}

	bool FNavigationPolygonRecordingControl::RefreshIdentity(EPolygonRecordingChannelOwner ChannelOwner)
	{
		const FPolygonRecordingIdentity Current = Operations.GetIdentity();
		if (Current.SessionId == Identity.SessionId && Current.InstanceId == Identity.InstanceId)
		{
			return false;
		}

		ResetPreference(ChannelOwner);
		Identity = Current;
		MutationSequences.Reset();
		Phase = EPhase::Idle;

		return true;
	}

	FPolygonRecordingPublication FNavigationPolygonRecordingControl::Snapshot(const FGuid& RequestId)
	{
		FPolygonRecordingPublication Publication;
		Publication.Generation = Generation;
		Publication.bValid = !bShutdown;
		FNavigationPolygonRecordingStatusMessage& Status = Publication.Status;
		Status.RequestId = RequestId;
		Status.SessionId = Identity.SessionId;
		Status.InstanceId = Identity.InstanceId;
		Status.RuntimeId = RuntimeId;
		Status.StateRevision = ++StateRevision;
		Status.ControlEpoch = ControlEpoch;
		Status.bDesiredEnabled = bDesiredEnabled;
		Status.bRecordingStarted = Phase == EPhase::Started;
		Status.bRecordPolygonsByDefault = !bHasMutation && Operations.bRecordingSupported && ShouldRecordPolygonsByDefault();
		GetNavigationTileRecordingLimits(Status.PolygonWindowTiles, Status.PolygonBytesPerSecond);
		const FPolygonRecordingChannel Channel = Operations.ReadChannel();
		const bool bInsightsEnabled = IsNavigationInsightsEnabled();
		Status.bChannelAvailable = Operations.bRecordingSupported && Channel.bAvailable;
		Status.bChannelEnabled = Status.bChannelAvailable && Channel.bEnabled;
		if (!Operations.bRecordingSupported)
		{
			Status.Reason = ENavigationPolygonRecordingReason::RecordingUnavailable;
		}
		else if (!Channel.bAvailable)
		{
			Status.Reason = ENavigationPolygonRecordingReason::ChannelUnavailable;
		}
		else if (!bInsightsEnabled)
		{
			// Kill switch intentionally suppresses recording; report disabled rather than an apply failure.
			Status.Result = ENavigationPolygonRecordingResult::Accepted;
			Status.Reason = ENavigationPolygonRecordingReason::None;
		}
		else if ((bHasMutation || bDefaultApplied) && Channel.bEnabled != (bDesiredEnabled && Status.bRecordingStarted))
		{
			Status.Result = ENavigationPolygonRecordingResult::Rejected;
			Status.Reason = ENavigationPolygonRecordingReason::ApplyFailed;
		}
		else
		{
			Status.Result = ENavigationPolygonRecordingResult::Accepted;
			Status.Reason = bHasMutation && bDesiredEnabled && !Status.bRecordingStarted ?
				ENavigationPolygonRecordingReason::AwaitingRecording : ENavigationPolygonRecordingReason::None;
		}

		return Publication;
	}

	FPolygonRecordingPublication FNavigationPolygonRecordingControl::HandleRequest(
		const FNavigationPolygonRecordingRequestMessage& Request, uint64 ExpectedEndpoint)
	{
		UE::TScopeLock Lock(ControlLock);
		if (bShutdown || ExpectedEndpoint != EndpointGeneration)
		{
			return {};
		}

		RefreshIdentity();

		return HandleRequestLocked(Request, true);
	}

	FPolygonRecordingPublication FNavigationPolygonRecordingControl::HandleLocalRequest(
		const FNavigationPolygonRecordingRequestMessage& Request)
	{
		UE::TScopeLock Lock(ControlLock);
		if (bShutdown)
		{
			return {};
		}

		RefreshIdentity();

		return HandleRequestLocked(Request, false);
	}

	FPolygonRecordingPublication FNavigationPolygonRecordingControl::HandleRequestLocked(
		const FNavigationPolygonRecordingRequestMessage& Request, bool bAllowSessionBootstrap)
	{
		const bool bMutates = Request.bSetEnabled || Request.bSetRecordingLimits;
		const bool bIdentityMatches = Identity.SessionId.IsValid() && Identity.InstanceId.IsValid()
			&& Request.InstanceId == Identity.InstanceId
			&& (Request.RuntimeId == RuntimeId || (!bMutates && !Request.RuntimeId.IsValid()))
			&& (Request.SessionId == Identity.SessionId
				|| (bAllowSessionBootstrap && !bMutates && !Request.SessionId.IsValid()));
		if (!bIdentityMatches)
		{
			FPolygonRecordingPublication Publication = Snapshot(Request.RequestId);
			Publication.Status.Result = ENavigationPolygonRecordingResult::Rejected;
			Publication.Status.Reason = ENavigationPolygonRecordingReason::IdentityMismatch;

			return Publication;
		}

		if (bMutates && (!Request.ControlClientId.IsValid() || Request.MutationSequence == 0
			|| (Request.bSetRecordingLimits && (Request.PolygonWindowTiles < 1 || Request.PolygonWindowTiles > 63
				|| Request.PolygonBytesPerSecond < 1024 || Request.PolygonBytesPerSecond > 16 * 1024 * 1024))))
		{
			FPolygonRecordingPublication Publication = Snapshot(Request.RequestId);
			Publication.Status.Result = ENavigationPolygonRecordingResult::Rejected;
			Publication.Status.Reason = ENavigationPolygonRecordingReason::InvalidMutation;
			return Publication;
		}

		if (bMutates && Operations.bRecordingSupported && Operations.ReadChannel().bAvailable)
		{
			if (Request.ControlEpoch != ControlEpoch)
			{
				FPolygonRecordingPublication Publication = Snapshot(Request.RequestId);
				Publication.Status.Result = ENavigationPolygonRecordingResult::Rejected;
				Publication.Status.Reason = ENavigationPolygonRecordingReason::ControlCapacity;

				return Publication;
			}

			const uint64* const PreviousSequence = MutationSequences.Find(Request.ControlClientId);
			if (!PreviousSequence && MutationSequences.Num() >= 256)
			{
				++ControlEpoch;
				MutationSequences.Reset();
				FPolygonRecordingPublication Publication = Snapshot(Request.RequestId);
				Publication.Status.Result = ENavigationPolygonRecordingResult::Rejected;
				Publication.Status.Reason = ENavigationPolygonRecordingReason::ControlCapacity;
				return Publication;
			}
			if (PreviousSequence
				&& Request.MutationSequence <= *PreviousSequence)
			{
				FPolygonRecordingPublication Publication = Snapshot(Request.RequestId);
				if (!Request.bSetEnabled && Publication.Status.Reason == ENavigationPolygonRecordingReason::ApplyFailed)
				{
					Publication.Status.Result = ENavigationPolygonRecordingResult::Accepted;
					Publication.Status.Reason = ENavigationPolygonRecordingReason::None;
				}

				return Publication;
			}

			const FGuid PreviousMutationRequestId = MutationRequestId;
			const bool bPreviouslyHadMutation = bHasMutation;
			const bool bPreviouslyDefaultApplied = bDefaultApplied;
			const bool bPreviousDesiredEnabled = bDesiredEnabled;
			const bool bPreviousRecordingLimits = bHasRecordingLimits;
			const int32 PreviousWindowTiles = PolygonWindowTiles;
			const int32 PreviousBytesPerSecond = PolygonBytesPerSecond;
			if (Request.bSetEnabled)
			{
				MutationRequestId = Request.RequestId;
				bHasMutation = true;
				bDefaultApplied = false;
				bDesiredEnabled = Request.bEnabled;
			}
			if (Request.bSetRecordingLimits)
			{
				bHasRecordingLimits = true;
				PolygonWindowTiles = Request.PolygonWindowTiles;
				PolygonBytesPerSecond = Request.PolygonBytesPerSecond;
			}

			const bool bApplicableEnabled = bDesiredEnabled && Phase == EPhase::Started && IsNavigationInsightsEnabled();
			if (Request.bSetEnabled)
			{
				if (Operations.ReadChannel().bEnabled != bApplicableEnabled)
				{
					if (!bApplicableEnabled)
					{
						// Viewer window closures need the channel; Rewind would otherwise keep showing the last windows.
						Operations.CloseViewerWindows();
					}

					ApplyChannel(bApplicableEnabled);
				}
				else
				{
					ApplyRecordingLimits(bApplicableEnabled);
				}
			}
			else if (Request.bSetRecordingLimits)
			{
				// Limits-only requests never toggle the channel; apply limits only when the channel is active.
				ApplyRecordingLimits(Operations.ReadChannel().bEnabled && Phase == EPhase::Started && IsNavigationInsightsEnabled());
			}

			FPolygonRecordingPublication Publication = Snapshot(Request.RequestId);
			if (Request.bSetEnabled && Publication.Status.Reason == ENavigationPolygonRecordingReason::ApplyFailed)
			{
				MutationRequestId = PreviousMutationRequestId;
				bHasMutation = bPreviouslyHadMutation;
				bDefaultApplied = bPreviouslyDefaultApplied;
				bDesiredEnabled = bPreviousDesiredEnabled;
				bHasRecordingLimits = bPreviousRecordingLimits;
				PolygonWindowTiles = PreviousWindowTiles;
				PolygonBytesPerSecond = PreviousBytesPerSecond;
				ApplyRecordingLimits(Operations.ReadChannel().bEnabled && Phase == EPhase::Started && IsNavigationInsightsEnabled());
				Publication.Status.bDesiredEnabled = bDesiredEnabled;
				Publication.Status.bRecordPolygonsByDefault = !bHasMutation && Operations.bRecordingSupported && ShouldRecordPolygonsByDefault();
				GetNavigationTileRecordingLimits(
					Publication.Status.PolygonWindowTiles, Publication.Status.PolygonBytesPerSecond);
			}
			else
			{
				if (Request.bSetEnabled)
				{
					bPreserveChannelOnStartRetry = false;
				}
				else if (Publication.Status.Reason == ENavigationPolygonRecordingReason::ApplyFailed)
				{
					// Limits-only requests do not toggle the channel, so an unrelated enablement mismatch is not a failure of this request.
					Publication.Status.Result = ENavigationPolygonRecordingResult::Accepted;
					Publication.Status.Reason = ENavigationPolygonRecordingReason::None;
					if (Phase == EPhase::Started && bHasMutation && !bDesiredEnabled && Publication.Status.bChannelEnabled)
					{
						bPreserveChannelOnStartRetry = true;
					}
				}
				MutationSequences.Add(Request.ControlClientId, Request.MutationSequence);
			}
			if (Request.bSetEnabled && !bApplicableEnabled && Publication.Status.Reason != ENavigationPolygonRecordingReason::ApplyFailed)
			{
				Operations.ClearEditorViewpoints();
			}

			return Publication;
		}

		return Snapshot(Request.RequestId);
	}

	bool FNavigationPolygonRecordingControl::KeepViewpoint(
		const FNavigationPolygonRecordingViewpointMessage& Viewpoint, uint64 ExpectedEndpoint, double Now)
	{
		UE::TScopeLock Lock(ControlLock);
		if (bShutdown || ExpectedEndpoint != EndpointGeneration)
		{
			return false;
		}

		return KeepViewpointLocked(Viewpoint, Now);
	}

	bool FNavigationPolygonRecordingControl::KeepLocalViewpoint(
		const FNavigationPolygonRecordingViewpointMessage& Viewpoint, double Now)
	{
		UE::TScopeLock Lock(ControlLock);
		if (bShutdown)
		{
			return false;
		}

		return KeepViewpointLocked(Viewpoint, Now);
	}

	bool FNavigationPolygonRecordingControl::KeepViewpointLocked(
		const FNavigationPolygonRecordingViewpointMessage& Viewpoint, double Now)
	{
		RefreshIdentity();
		if (!Identity.SessionId.IsValid() || !Identity.InstanceId.IsValid()
			|| Viewpoint.SessionId != Identity.SessionId || Viewpoint.InstanceId != Identity.InstanceId
			|| Viewpoint.RuntimeId != RuntimeId
			|| Phase != EPhase::Started || !Operations.bRecordingSupported || !Operations.ReadChannel().bEnabled)
		{
			return false;
		}

		// Kept under the control lock so a concurrent stop or disable cannot be followed by a stale viewpoint.
		return SetNavigationEditorViewpoint(Viewpoint.EditorInstanceId, Viewpoint.Location,
			Viewpoint.LifetimeSeconds, Now);
	}

	FPolygonRecordingPublication FNavigationPolygonRecordingControl::Clear()
	{
		UE::TScopeLock Lock(ControlLock);
		if (bShutdown)
		{
			return {};
		}

		const bool bReset = RefreshIdentity();
		Phase = EPhase::Starting;
		Operations.ClearEditorViewpoints();
		FPolygonRecordingPublication Publication = Snapshot(MutationRequestId);
		if (bReset)
		{
			Publication.Status.Reason = ENavigationPolygonRecordingReason::SessionReset;
		}

		return Publication;
	}

	FPolygonRecordingPublication FNavigationPolygonRecordingControl::RecordingStarted(EPolygonRecordingStart Start)
	{
		UE::TScopeLock Lock(ControlLock);
		if (bShutdown)
		{
			return {};
		}

		const bool bReset = RefreshIdentity();
		if (Start == EPolygonRecordingStart::Retry && Phase == EPhase::Started && bPreserveChannelOnStartRetry
			&& IsNavigationInsightsEnabled())
		{
			// Replaying an older disable here would discard limits accepted on the independently enabled channel.
			return {};
		}
		bPreserveChannelOnStartRetry = false;
		Phase = EPhase::Started;
		if (!IsNavigationInsightsEnabled())
		{
			if (bHasMutation || bDefaultApplied)
			{
				Operations.CloseViewerWindows();
				ApplyChannel(false);
			}
			else if (bHasRecordingLimits)
			{
				ApplyRecordingLimits(false);
			}
			if (bDefaultApplied)
			{
				bDefaultApplied = false;
				bDesiredEnabled = false;
			}
		}
		else if (bHasMutation)
		{
			ApplyChannel(bDesiredEnabled);
		}
		else if (!bReset && ShouldRecordPolygonsByDefault() && !Operations.ReadChannel().bEnabled)
		{
			bDefaultApplied = true;
			bDesiredEnabled = true;
			ApplyChannel(true);
		}
		else if (!bReset && !ShouldRecordPolygonsByDefault())
		{
			if (bDefaultApplied)
			{
				Operations.CloseViewerWindows();
				ApplyChannel(false);
			}
			else if (bHasRecordingLimits && Operations.ReadChannel().bEnabled)
			{
				ApplyRecordingLimits(true);
			}
			bDefaultApplied = false;
			bDesiredEnabled = false;
		}
		else if (!bReset && bHasRecordingLimits && Operations.ReadChannel().bEnabled)
		{
			ApplyRecordingLimits(true);
		}

		FPolygonRecordingPublication Publication = Snapshot(MutationRequestId);
		if (bReset)
		{
			Publication.Status.Reason = ENavigationPolygonRecordingReason::SessionReset;
		}

		return Publication;
	}

	FPolygonRecordingPublication FNavigationPolygonRecordingControl::RecordingStopped(EPolygonRecordingChannelOwner ChannelOwner)
	{
		UE::TScopeLock Lock(ControlLock);
		if (bShutdown)
		{
			return {};
		}

		const bool bReset = RefreshIdentity(ChannelOwner);
		Phase = EPhase::Idle;
		Operations.CloseViewerWindows();
		Operations.ClearEditorViewpoints();
		if (bHasMutation || bDefaultApplied)
		{
			// Rewind has already restored the polygon channel before calling the stop hook.
			if (ChannelOwner == EPolygonRecordingChannelOwner::Rewind)
			{
				ApplyRecordingLimits(false);
			}
			else
			{
				ApplyChannel(false);
			}
		}
		else if (bHasRecordingLimits)
		{
			ApplyRecordingLimits(false);
		}
		if (bDefaultApplied)
		{
			bDefaultApplied = false;
			bDesiredEnabled = false;
		}

		FPolygonRecordingPublication Publication = Snapshot(MutationRequestId);
		Publication.bRefreshStoppedChannel = true;
		if (bReset)
		{
			Publication.Status.Reason = ENavigationPolygonRecordingReason::SessionReset;
		}

		return Publication;
	}

	FPolygonRecordingPublication FNavigationPolygonRecordingControl::DisableForKillSwitch()
	{
		UE::TScopeLock Lock(ControlLock);
		if (bShutdown)
		{
			return {};
		}

		Operations.CloseViewerWindows();
		Operations.ClearEditorViewpoints();
		if (bHasMutation || bDefaultApplied || Operations.ReadChannel().bEnabled)
		{
			ApplyChannel(false);
		}
		else if (bHasRecordingLimits)
		{
			ApplyRecordingLimits(false);
		}
		if (bDefaultApplied)
		{
			bDefaultApplied = false;
			bDesiredEnabled = false;
		}

		return Snapshot(MutationRequestId);
	}

	uint64 FNavigationPolygonRecordingControl::ReplaceEndpoint()
	{
		UE::TScopeLock Lock(ControlLock);
		const bool bKeepDefaultStarted = Phase == EPhase::Started && bDefaultApplied && !bHasMutation && ShouldRecordPolygonsByDefault();
		if (EndpointGeneration != 0 || Phase != EPhase::Idle)
		{
			ResetPreference();
		}
		RefreshIdentity();
		if (bKeepDefaultStarted && Phase == EPhase::Started && !Operations.ReadChannel().bEnabled)
		{
			bDefaultApplied = true;
			bDesiredEnabled = true;
			ApplyChannel(true);
		}
		++EndpointGeneration;

		return EndpointGeneration;
	}

	FPolygonRecordingPublication FNavigationPolygonRecordingControl::EndpointReady()
	{
		UE::TScopeLock Lock(ControlLock);
		FPolygonRecordingPublication Publication = Snapshot(MutationRequestId);
		Publication.Status.Reason = ENavigationPolygonRecordingReason::SessionReset;

		return Publication;
	}

	void FNavigationPolygonRecordingControl::RefreshStoppedPublication(FPolygonRecordingPublication& Publication)
	{
		UE::TScopeLock Lock(ControlLock);
		RefreshIdentity();
		if (!IsPublicationCurrentLocked(Publication) || Phase != EPhase::Idle)
		{
			Publication.bValid = false;
			return;
		}
		Publication = Snapshot(MutationRequestId);
	}

	bool FNavigationPolygonRecordingControl::IsPublicationCurrent(
		const FPolygonRecordingPublication& Publication)
	{
		UE::TScopeLock Lock(ControlLock);
		if (!bShutdown)
		{
			RefreshIdentity();
		}

		return IsPublicationCurrentLocked(Publication);
	}

	bool FNavigationPolygonRecordingControl::IsPublicationCurrentLocked(
		const FPolygonRecordingPublication& Publication) const
	{
		return Publication.bValid && !bShutdown && Publication.Generation == Generation;
	}

	void FNavigationPolygonRecordingControl::Shutdown(EPolygonRecordingChannelOwner ChannelOwner)
	{
		UE::TScopeLock Lock(ControlLock);
		ResetPreference(ChannelOwner);
		bShutdown = true;
#if WITH_NAVIGATION_INSIGHTS_REWIND
		Manager.Reset();
#endif
	}

	FNavigationPolygonRecordingExtension::FNavigationPolygonRecordingExtension(
		EPolygonRecordingChannelOwner InChannelOwner, TFunction<bool()> InIsRecording)
		: ChannelOwner(InChannelOwner)
		, IsRecording(MoveTemp(InIsRecording))
		, ExtensionId(NextExtensionId.fetch_add(1, std::memory_order_relaxed))
	{
#if !OBJECT_PROPERTY_TRACE_ENABLED
		RecordingChannels[1].Name = nullptr;
#endif
		UE::TScopeLock Lock(ExtensionsLock);
		NextExtension = FirstExtension;
		FirstExtension = this;
	}

	FNavigationPolygonRecordingExtension::~FNavigationPolygonRecordingExtension()
	{
		UE::TScopeLock Lock(ExtensionsLock);
		FNavigationPolygonRecordingExtension** Link = &FirstExtension;
		while (*Link && *Link != this)
		{
			Link = &(*Link)->NextExtension;
		}

		if (*Link)
		{
			*Link = NextExtension;
		}

		Shutdown();
	}

	FNavigationPolygonRecordingExtension::FNavigationPolygonRecordingExtension(
		TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> InControl, EPolygonRecordingChannelOwner InChannelOwner)
		: FNavigationPolygonRecordingExtension(InChannelOwner)
	{
		Control = MoveTemp(InControl);
	}

	TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>
	FNavigationPolygonRecordingExtension::GetControlLocked()
	{
		if (!Control)
		{
			Control = MakeShared<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>();
			if (bHasSavedState)
			{
				Control->RestoreState(SavedState);
			}
		}

		return Control.ToSharedRef();
	}

	bool FNavigationPolygonRecordingExtension::WithExtension(uint64 InExtensionId,
		TFunctionRef<void(FNavigationPolygonRecordingExtension&)> Operation)
	{
		UE::TScopeLock Lock(ExtensionsLock);
		for (FNavigationPolygonRecordingExtension* Extension = FirstExtension;
			Extension; Extension = Extension->NextExtension)
		{
			if (Extension->ExtensionId == InExtensionId)
			{
				Operation(*Extension);

				return true;
			}
		}

		return false;
	}

#if WITH_DEV_AUTOMATION_TESTS
	bool FNavigationPolygonRecordingExtension::HasAllocatedControl()
	{
		UE::TScopeLock Lock(ExtensionLock);

		return Control.IsValid();
	}
#endif

	TSharedPtr<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>
	FNavigationPolygonRecordingExtension::GetControlForExtension(uint64 InExtensionId)
	{
		TSharedPtr<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl;
		WithExtension(InExtensionId, [&LiveControl](FNavigationPolygonRecordingExtension& Extension)
		{
			UE::TScopeLock Lock(Extension.ExtensionLock);
			if (!Extension.bHasSavedState || !Extension.SavedState.bShutdown)
			{
				LiveControl = Extension.GetControlLocked();
			}
		});

		return LiveControl;
	}

	void FNavigationPolygonRecordingExtension::ReleaseIdleControl()
	{
		UE::TScopeLock Lock(ExtensionLock);
		if (!Control || Control.GetSharedReferenceCount() != 1 || IsNavigationInsightsCollectionRequested()
			|| IsNavigationEventsChannelEnabled() || IsNavigationTileDebugEnabled())
		{
			return;
		}

		SavedState = Control->SaveState();
		bHasSavedState = true;
		Control.Reset();
	}

	void FNavigationPolygonRecordingExtension::DisableAllOwnedChannels()
	{
		TArray<uint64> ExtensionIds;
		{
			UE::TScopeLock Lock(ExtensionsLock);
			for (FNavigationPolygonRecordingExtension* Extension = FirstExtension;
				Extension; Extension = Extension->NextExtension)
			{
				ExtensionIds.Add(Extension->ExtensionId);
			}
		}

		for (const uint64 Id : ExtensionIds)
		{
			WithExtension(Id, [](FNavigationPolygonRecordingExtension& Extension)
			{
				UE::TScopeLock Lock(Extension.ExtensionLock);
				if (Extension.bHasSavedState && Extension.SavedState.bShutdown)
				{
					return;
				}

				Extension.bChannelsResendRequested = false;
				Extension.DirtyDebugRecordingGeneration = 0;
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
				for (FRecordingChannelState& State : Extension.RecordingChannels)
				{
					if (State.Channel)
					{
						if (State.bHasOriginalState)
						{
							// Channels enabled by the extension return to their saved original state.
							State.Channel->Toggle(State.bOriginalEnabled);
						}
						else if (State.bNavigationOwned)
						{
							// Rewind owns core channels (Object, ObjectProperties, Frame); turn off only navigation channels.
							State.Channel->Toggle(false);
						}
					}
					State.bHasOriginalState = false;
					State.Channel = nullptr;
				}
#endif
				if (Extension.Control)
				{
					const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl = Extension.Control.ToSharedRef();
					Publish(LiveControl, LiveControl->DisableForKillSwitch(), Extension.ExtensionId);
				}
			});
		}
	}

	void FNavigationPolygonRecordingExtension::Clear()
	{
		ResetNavigationPathfindingRecordingEpoch();
		UE::TScopeLock Lock(ExtensionLock);
		StartRevision.fetch_add(1, std::memory_order_release);
		if (bHasSavedState && SavedState.bShutdown)
		{
			return;
		}
		const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl = GetControlLocked();
		Publish(LiveControl, LiveControl->Clear(), ExtensionId);
	}

	void FNavigationPolygonRecordingExtension::RecordingStarted()
	{
		uint64 Revision = 0;
		{
			UE::TScopeLock Lock(ExtensionLock);
			Revision = StartRevision.load(std::memory_order_acquire);
			if ((bHasSavedState && SavedState.bShutdown) || (IsRecording && !IsRecording()) || !IsNavigationInsightsEnabled())
			{
				return;
			}
			// PIE can enter BeginPlay as soon as the trace connection callback returns.
			EnableNavigationChannelsLocked();
		}
		if (!IsInGameThread())
		{
			// A worker can connect during a world tick. Initialize the polygon control between ticks.
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([InExtensionId = ExtensionId, Revision](float)
			{
				WithExtension(InExtensionId, [Revision](FNavigationPolygonRecordingExtension& Extension)
				{
					Extension.StartRecording(Revision);
				});
				return false;
			}));

			return;
		}

		StartRecording(Revision);
	}

	void FNavigationPolygonRecordingExtension::StartRecording(uint64 Revision)
	{
		UE::TScopeLock Lock(ExtensionLock);
		if (Revision != StartRevision.load(std::memory_order_acquire)
			|| (bHasSavedState && SavedState.bShutdown) || (IsRecording && !IsRecording())
			|| !IsNavigationInsightsEnabled())
		{
			return;
		}
		const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl = GetControlLocked();
		EnableNavigationChannelsLocked();
		Publish(LiveControl, LiveControl->RecordingStarted(), ExtensionId);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
			[InExtensionId = ExtensionId, Revision, Attempt = 0](float) mutable
			{
				bool bRetry = false;
				WithExtension(InExtensionId, [Revision, Attempt = ++Attempt, &bRetry](FNavigationPolygonRecordingExtension& Extension)
				{
					bRetry = Extension.RetryRecordingChannels(Revision, Attempt);
				});
				return bRetry;
			}));
	}

	bool FNavigationPolygonRecordingExtension::EnableNavigationChannelsLocked()
	{
		if (!IsNavigationInsightsEnabled())
		{
			return false;
		}
		if (DirtyDebugRecordingGeneration == 0)
		{
			DirtyDebugRecordingGeneration = BeginNavigationDirtyDebugRecordingGeneration();
		}

		bool bAllEnabled = true;
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
		for (FRecordingChannelState& State : RecordingChannels)
		{
			if (!State.Name)
			{
				continue;
			}
			if (!State.Channel)
			{
				State.Channel = Trace::FindChannel(State.Name);
			}
			if (!State.Channel)
			{
				bAllEnabled = false;
				continue;
			}
			if (ChannelOwner == EPolygonRecordingChannelOwner::Extension && !State.bHasOriginalState)
			{
				State.bOriginalEnabled = State.Channel->IsEnabled();
				State.bHasOriginalState = true;
			}
			bool bToggled = true;
			if (IsInGameThread() && State.Name == RecordingChannels[4].Name)
			{
				ToggleNavigationPathfindingChannel(true);
			}
			else
			{
				// Navigation's game-thread gate poll can initialize the pathfinding observer after the channel is enabled.
				bToggled = State.Channel->Toggle(true);
			}
			const bool bEnabled = State.Channel->IsEnabled();
			bAllEnabled = bAllEnabled && bToggled && bEnabled;
		}
#endif
		if (bAllEnabled && !bChannelsResendRequested && IsInGameThread())
		{
			RequestNavigationDirtyDebugResend(false);
			bChannelsResendRequested = true;
		}
		return bAllEnabled;
	}

	bool FNavigationPolygonRecordingExtension::RetryRecordingChannels(uint64 Revision, int32 Attempt)
	{
		UE::TScopeLock Lock(ExtensionLock);
		if (Revision != StartRevision.load(std::memory_order_acquire)
			|| (bHasSavedState && SavedState.bShutdown) || (IsRecording && !IsRecording())
			|| !IsNavigationInsightsEnabled())
		{
			return false;
		}
		const bool bAllEnabled = EnableNavigationChannelsLocked();
		const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl = GetControlLocked();
		const FPolygonRecordingPublication Publication = LiveControl->RecordingStarted(EPolygonRecordingStart::Retry);
		if (Publication.bValid)
		{
			Publish(LiveControl, Publication, ExtensionId);
		}
		const bool bPolygonPending = Publication.Status.Reason == ENavigationPolygonRecordingReason::ChannelUnavailable
			|| Publication.Status.Reason == ENavigationPolygonRecordingReason::ApplyFailed;
		if (bAllEnabled && !bPolygonPending)
		{
			return false;
		}
		constexpr int32 MaxRetries = 5;
		if (Attempt >= MaxRetries)
		{
			UE_LOGF(LogNavigationRecordingStartup, Warning, "Recording channels did not enable after %d tick retries; required_enabled=%d polygon_reason=%u",
				MaxRetries, bAllEnabled, static_cast<uint32>(Publication.Status.Reason));
			return false;
		}
		return true;
	}

	void FNavigationPolygonRecordingExtension::RestoreNavigationChannelsLocked()
	{
		bChannelsResendRequested = false;
		DirtyDebugRecordingGeneration = 0;
#if (UE_TRACE_ENABLED || UE_TRACE_MINIMAL_ENABLED) && OBJECT_TRACE_ENABLED
		for (FRecordingChannelState& State : RecordingChannels)
		{
			if (State.bHasOriginalState)
			{
				const bool bToggled = State.Channel->Toggle(State.bOriginalEnabled);
				const bool bEnabled = State.Channel->IsEnabled();
				if (bToggled != State.bOriginalEnabled || bEnabled != State.bOriginalEnabled)
				{
					UE_LOGF(LogNavigationRecordingStartup, Warning, "Could not restore recording channel %ls to enabled=%d", State.Name, State.bOriginalEnabled);
				}
			}
			State.bHasOriginalState = false;
			State.Channel = nullptr;
		}
#endif
		RequestNavigationInsightsGateUpdate();
	}

	void FNavigationPolygonRecordingExtension::RecordingStopped()
	{
		UE::TScopeLock Lock(ExtensionLock);
		StartRevision.fetch_add(1, std::memory_order_release);
		if (bHasSavedState && SavedState.bShutdown)
		{
			return;
		}
		const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl = GetControlLocked();
		RestoreNavigationChannelsLocked();
		Publish(LiveControl, LiveControl->RecordingStopped(ChannelOwner), ExtensionId);
	}

	void FNavigationPolygonRecordingExtension::Shutdown()
	{
		UE::TScopeLock Lock(ExtensionLock);
		if (SavedState.bShutdown && !Control)
		{
			return;
		}
		StartRevision.fetch_add(1, std::memory_order_release);
		RestoreNavigationChannelsLocked();
		if (Control)
		{
			Control->Shutdown(ChannelOwner);
			Control.Reset();
		}

		SavedState.bShutdown = true;
		bHasSavedState = true;
	}

	FNavigationPolygonRecordingStatusMessage FNavigationPolygonRecordingExtension::ApplyLocalRequest(
		const FNavigationPolygonRecordingRequestMessage& Request)
	{
		UE::TScopeLock Lock(ExtensionLock);
		const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl = GetControlLocked();
		const FPolygonRecordingPublication Publication = LiveControl->HandleLocalRequest(Request);
		Publish(LiveControl, Publication, ExtensionId);
		if (!Publication.bValid)
		{
			FNavigationPolygonRecordingStatusMessage Unavailable;
			Unavailable.RequestId = Request.RequestId;
			Unavailable.SessionId = FApp::GetSessionId();
			Unavailable.InstanceId = FApp::GetInstanceId();
			Unavailable.RuntimeId = GetPolygonRecordingRuntimeId();

			return Unavailable;
		}

		return Publication.Status;
	}

	bool FNavigationPolygonRecordingExtension::ApplyLocalViewpoint(
		const FNavigationPolygonRecordingViewpointMessage& Viewpoint)
	{
		bool bKept = false;
		{
			UE::TScopeLock Lock(ExtensionLock);
			if (!Control && !IsNavigationTileDebugEnabled())
			{
				return false;
			}

			const TSharedRef<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl = GetControlLocked();
			bKept = LiveControl->KeepLocalViewpoint(Viewpoint, FPlatformTime::Seconds());
		}

		ReleaseIdleControl();

		return bKept;
	}

	bool FNavigationPolygonRecordingExtension::IsPublicationCurrent(const FPolygonRecordingPublication& Publication)
	{
		UE::TScopeLock Lock(ExtensionLock);
		if (Control)
		{
			return Control->IsPublicationCurrent(Publication);
		}

		return bHasSavedState && Publication.bValid && !SavedState.bShutdown
			&& SavedState.Generation == Publication.Generation
			&& SavedState.Identity.SessionId == FApp::GetSessionId()
			&& SavedState.Identity.InstanceId == FApp::GetInstanceId();
	}

	void FNavigationPolygonRecordingExtension::Publish(
		const TSharedPtr<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe>& InControl,
		const FPolygonRecordingPublication& Publication, uint64 InExtensionId)
	{
		// A pending status owns its control until delivery; shutdown invalidates it before module teardown.
		AsyncTask(ENamedThreads::GameThread,
			[Pinned = InControl, Publication = Publication, InExtensionId]() mutable
			{
				ON_SCOPE_EXIT
				{
					Pinned.Reset();
					WithExtension(InExtensionId, [](FNavigationPolygonRecordingExtension& Extension)
					{
						Extension.ReleaseIdleControl();
					});
				};

				if (Pinned && Publication.bRefreshStoppedChannel)
				{
					Pinned->RefreshStoppedPublication(Publication);
				}
				const auto IsCurrent = [&Pinned, &Publication, InExtensionId]()
				{
					if (Pinned)
					{
						return Pinned->IsPublicationCurrent(Publication);
					}

					bool bCurrent = false;
					WithExtension(InExtensionId,
						[&bCurrent, &Publication](FNavigationPolygonRecordingExtension& Extension)
						{
							bCurrent = Extension.IsPublicationCurrent(Publication);
						});

					return bCurrent;
				};
				if (IsCurrent())
				{
#if WITH_NAVIGATION_INSIGHTS_REWIND
					TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> Manager;
					if (Pinned)
					{
						Manager = Pinned->GetPublicationManager(Publication);
					}
					else
					{
						WithExtension(InExtensionId,
							[&Manager, &Publication](FNavigationPolygonRecordingExtension& Extension)
							{
								UE::TScopeLock Lock(Extension.ExtensionLock);
								Manager = Extension.Control
									? Extension.Control->GetPublicationManager(Publication) : Extension.SavedState.Manager.Pin();
							});
					}

					if (Manager && Manager->GetMessageBusEndPoint().IsValid())
					{
						Manager->PublishMessage(Publication.Status);
					}
#endif

					if (IsCurrent())
					{
						UE::NavigationInsights::OnLocalPolygonRecordingStatus().Broadcast(Publication.Status);
					}
				}
			});
	}

#if WITH_NAVIGATION_INSIGHTS_REWIND
	void FNavigationPolygonRecordingControl::SetManager(
		const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager>& InManager)
	{
		UE::TScopeLock Lock(ControlLock);
		Manager = InManager;
	}

	TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager>
	FNavigationPolygonRecordingControl::GetPublicationManager(const FPolygonRecordingPublication& Publication)
	{
		UE::TScopeLock Lock(ControlLock);
		if (!bShutdown)
		{
			RefreshIdentity();
		}

		if (!IsPublicationCurrentLocked(Publication))
		{
			return nullptr;
		}

		return Manager.Pin();
	}

	void FNavigationPolygonRecordingExtension::RegisterMessageHandlers(
		const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager>& InManager,
		FMessageEndpointBuilder& Builder)
	{
		uint64 Endpoint = 0;
		{
			UE::TScopeLock Lock(ExtensionLock);
			if (Control)
			{
				Endpoint = Control->ReplaceEndpoint();
				Control->SetManager(InManager);
			}
			else
			{
				FNavigationPolygonRecordingControl IdleControl;
				if (bHasSavedState)
				{
					IdleControl.RestoreState(SavedState);
				}

				Endpoint = IdleControl.ReplaceEndpoint();
				IdleControl.SetManager(InManager);
				SavedState = IdleControl.SaveState();
				bHasSavedState = true;
			}
		}

		Builder.Handling<FNavigationPolygonRecordingRequestMessage>(
			[Id = ExtensionId, WeakManager = InManager.ToWeakPtr(), Endpoint](
				const FNavigationPolygonRecordingRequestMessage& Request, const TSharedRef<IMessageContext>&)
			{
				UE_AUTORTFM_ONCOMMIT(Id, WeakManager, Endpoint, Request)
				{
					AsyncTask(ENamedThreads::GameThread, [Id, WeakManager, Endpoint, Request]()
					{
						const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> Manager = WeakManager.Pin();
						if (Manager && Manager->GetMessageBusEndPoint().IsValid())
						{
							const TSharedPtr<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl =
								GetControlForExtension(Id);
							if (LiveControl)
							{
								Publish(LiveControl, LiveControl->HandleRequest(Request, Endpoint), Id);
							}
						}
					});
				};
			});
		Builder.Handling<FNavigationPolygonRecordingViewpointMessage>(
			[Id = ExtensionId, WeakManager = InManager.ToWeakPtr(), Endpoint](
				const FNavigationPolygonRecordingViewpointMessage& Viewpoint, const TSharedRef<IMessageContext>&)
			{
				UE_AUTORTFM_ONCOMMIT(Id, WeakManager, Endpoint, Viewpoint)
				{
					AsyncTask(ENamedThreads::GameThread, [Id, WeakManager, Endpoint, Viewpoint]()
					{
						const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager> Manager = WeakManager.Pin();
						if (Manager && Manager->GetMessageBusEndPoint().IsValid())
						{
							{
								const TSharedPtr<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl =
									GetControlForExtension(Id);
								if (LiveControl)
								{
									LiveControl->KeepViewpoint(Viewpoint, Endpoint, FPlatformTime::Seconds());
								}
							}

							WithExtension(Id, [](FNavigationPolygonRecordingExtension& Extension)
							{
								Extension.ReleaseIdleControl();
							});
						}
					});
				};
			});
		ReleaseIdleControl();
	}

	void FNavigationPolygonRecordingExtension::RegisterMessageTypes(
		const TSharedPtr<TraceBasedDebuggers::FRemoteSessionsManager>& InManager,
		FMessageEndpoint& Endpoint)
	{
		if (InManager)
		{
			InManager->RegisterExternalSupportedMessageType<FNavigationPolygonRecordingRequestMessage>();
			InManager->RegisterExternalSupportedMessageType<FNavigationPolygonRecordingStatusMessage>();
			InManager->RegisterExternalSupportedMessageType<FNavigationPolygonRecordingViewpointMessage>();
		}

		Endpoint.Subscribe<FNavigationPolygonRecordingRequestMessage>();
		Endpoint.Subscribe<FNavigationPolygonRecordingViewpointMessage>();
		FPolygonRecordingPublication Publication;
		TSharedPtr<FNavigationPolygonRecordingControl, ESPMode::ThreadSafe> LiveControl;
		{
			UE::TScopeLock Lock(ExtensionLock);
			LiveControl = Control;
			if (LiveControl)
			{
				Publication = LiveControl->EndpointReady();
			}
			else
			{
				FNavigationPolygonRecordingControl IdleControl;
				if (bHasSavedState)
				{
					IdleControl.RestoreState(SavedState);
				}

				Publication = IdleControl.EndpointReady();
				SavedState = IdleControl.SaveState();
				bHasSavedState = true;
			}
		}

		Publish(LiveControl, Publication, ExtensionId);
	}
#endif
}

namespace UE::NavigationInsights
{
	FNavigationPolygonRecordingStatusMessage Private::ApplyPolygonRecordingRequestToExtension(
		const FNavigationPolygonRecordingRequestMessage& Request,
		UE::Navigation::FNavigationPolygonRecordingExtension* Extension)
	{
		FNavigationPolygonRecordingStatusMessage Unavailable;
		Unavailable.RequestId = Request.RequestId;
		Unavailable.SessionId = FApp::GetSessionId();
		Unavailable.InstanceId = FApp::GetInstanceId();
		Unavailable.RuntimeId = UE::Navigation::GetPolygonRecordingRuntimeId();
		if (!ensureMsgf(IsInGameThread(), TEXT("Local polygon recording requests require the game thread.")))
		{
			return Unavailable;
		}

		if (!Extension)
		{
			return Unavailable;
		}

		return Extension->ApplyLocalRequest(Request);
	}

	FNavigationPolygonRecordingStatusMessage ApplyLocalPolygonRecordingRequest(
		const FNavigationPolygonRecordingRequestMessage& Request)
	{
		if (!IsInGameThread())
		{
			return Private::ApplyPolygonRecordingRequestToExtension(Request, nullptr);
		}

		const TArray<UE::Navigation::FNavigationPolygonRecordingExtension*> Extensions =
			IModularFeatures::Get().GetModularFeatureImplementations<UE::Navigation::FNavigationPolygonRecordingExtension>(
				UE::Navigation::FNavigationPolygonRecordingExtension::LocalControlFeatureName);
		return Private::ApplyPolygonRecordingRequestToExtension(Request,
			Extensions.IsEmpty() ? nullptr : Extensions[0]);
	}

	bool ApplyLocalPolygonRecordingViewpoint(const FNavigationPolygonRecordingViewpointMessage& Viewpoint)
	{
		if (!ensureMsgf(IsInGameThread(), TEXT("Local polygon recording viewpoints require the game thread.")))
		{
			return false;
		}

		const TArray<UE::Navigation::FNavigationPolygonRecordingExtension*> Extensions =
			IModularFeatures::Get().GetModularFeatureImplementations<UE::Navigation::FNavigationPolygonRecordingExtension>(
				UE::Navigation::FNavigationPolygonRecordingExtension::LocalControlFeatureName);

		return !Extensions.IsEmpty() && Extensions[0]->ApplyLocalViewpoint(Viewpoint);
	}

	FOnNavigationPolygonRecordingStatus& OnLocalPolygonRecordingStatus()
	{
		static FOnNavigationPolygonRecordingStatus Status;

		return Status;
	}
}
