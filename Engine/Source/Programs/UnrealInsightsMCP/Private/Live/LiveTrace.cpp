// Copyright Epic Games, Inc. All Rights Reserved.

#include "LiveTrace.h"
#include "UnrealInsightsMCP.h"

#include "Async/TaskGraphInterfaces.h"
#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "IMessageBus.h"
#include "IMessagingModule.h"
#include "ISessionInstanceInfo.h"
#include "ISessionManager.h"
#include "ISessionServicesModule.h"
#include "ITraceController.h"
#include "Interfaces/IPluginManager.h"
#include "JsonDomBuilder.h"
#include "Misc/CommandLine.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "Misc/PathViews.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Tasks/Task.h"

namespace UE::InsightsMCP::LiveTrace
{
namespace
{
	/** Discovery and status requests go out this often while a tool waits. */
	constexpr double RequestIntervalSeconds = 1.0;

	/** trace_targets lists the instances that answered within this many seconds; an exited client drops out. */
	constexpr double ActiveSeconds = 30.0;

	bool bEnabledInDaemon = false;
	bool bSwitchedOff = false;

	FString ErrorJson(const FString& Message)
	{
		return FJsonDomBuilder::FObject().Set(TEXT("error"), Message).ToString<TCondensedJsonPrintPolicy>();
	}

	FString GuidToString(const FGuid& Guid)
	{
		return Guid.ToString(EGuidFormats::DigitsWithHyphens);
	}

	const TCHAR* TraceSystemStatusToString(FTraceStatus::ETraceSystemStatus Status)
	{
		switch (Status)
		{
		case FTraceStatus::ETraceSystemStatus::NotAvailable:
			return TEXT("not_available");
		case FTraceStatus::ETraceSystemStatus::Available:
			return TEXT("available");
		case FTraceStatus::ETraceSystemStatus::TracingToServer:
			return TEXT("tracing_to_server");
		case FTraceStatus::ETraceSystemStatus::TracingToFile:
			return TEXT("tracing_to_file");
		case FTraceStatus::ETraceSystemStatus::TracingToSecureNetwork:
			return TEXT("tracing_to_secure_network");
		case FTraceStatus::ETraceSystemStatus::TracingToCustomRelay:
			return TEXT("tracing_to_custom_relay");
		default:
			return TEXT("unknown");
		}
	}

	/** The pid in "<computer>-<pid>", the engine's default instance name (FApp::GetInstanceName); 0 for another name. */
	int32 ProcessIdFromInstanceName(const FString& InstanceName)
	{
		int32 Dash = INDEX_NONE;
		if (!InstanceName.FindLastChar(TEXT('-'), Dash) || Dash + 1 >= InstanceName.Len())
		{
			return 0;
		}
		int64 ProcessId = 0;
		for (int32 Index = Dash + 1; Index < InstanceName.Len(); ++Index)
		{
			const TCHAR Char = InstanceName[Index];
			if (Char < TEXT('0') || Char > TEXT('9') || ProcessId > MAX_int32 / 10)
			{
				return 0;
			}
			ProcessId = ProcessId * 10 + (Char - TEXT('0'));
		}
		return ProcessId <= MAX_int32 ? static_cast<int32>(ProcessId) : 0;
	}

	int32 CountEnabledChannels(const FTraceStatus& Status)
	{
		int32 Count = 0;
		for (const TPair<uint32, FTraceStatus::FChannel>& Pair : Status.Channels)
		{
			Count += Pair.Value.bEnabled ? 1 : 0;
		}
		return Count;
	}

	/**
	 * An instance's trace status as the controller holds it, and when each kind of update last arrived
	 * (FPlatformTime::Seconds; 0 for never). The status, settings and channel replies arrive separately, so a field is
	 * known only once its update has arrived.
	 */
	struct FKnownStatus
	{
		FTraceStatus Status;
		double ReceivedSeconds = 0.0;
		double StatusSeconds = 0.0;
		double SettingsSeconds = 0.0;
		double ChannelsDescSeconds = 0.0;
		double ChannelsStatusSeconds = 0.0;

		bool HasSettings() const
		{
			return SettingsSeconds > 0.0;
		}

		/**
		 * Whether the channels and their enabled flags are known. A descriptions reply adds its channels as disabled, so
		 * the flags hold only once a states reply came at or after it. A target with trace compiled out has no channels
		 * and sends states replies only; it reports its trace system as not available, which tells its empty list from
		 * descriptions that have not arrived yet. (A target older than that field reads as not available too, until its
		 * descriptions arrive.)
		 */
		bool HasChannels() const
		{
			if (Status.Channels.Num() > 0)
			{
				return ChannelsDescSeconds > 0.0 && ChannelsStatusSeconds >= ChannelsDescSeconds;
			}
			return StatusSeconds > 0.0 && ChannelsStatusSeconds > 0.0
				&& Status.TraceSystemStatus == FTraceStatus::ETraceSystemStatus::NotAvailable;
		}

		/** Whether the status, settings and channel states have all arrived since AfterSeconds (descriptions do not change). */
		bool IsFreshSince(double AfterSeconds) const
		{
			return StatusSeconds > AfterSeconds && SettingsSeconds > AfterSeconds && ChannelsStatusSeconds > AfterSeconds
				&& HasChannels();
		}
	};

	class FLiveHost
	{
	public:
		/** Loads the messaging modules and creates the controller and the session manager, once; false with the reason. */
		bool EnsureMessaging(FString& OutError)
		{
			if (Controller.IsValid())
			{
				return true;
			}
			if (!StartError.IsEmpty())
			{
				OutError = StartError;
				return false;
			}

			const double StartSeconds = FPlatformTime::Seconds();
			// UdpMessaging enables its transport only with -Messaging, since FApp::IsGame() is true for Programs. The
			// session manager pings every 5 s by default, too slowly for a tool that waits about 2 s.
			if (!FParse::Param(FCommandLine::Get(), TEXT("Messaging")))
			{
				FCommandLine::Append(TEXT(" -Messaging"));
			}
			FCommandLine::Append(TEXT(" -SessionPingInterval=1"));

			FModuleManager& ModuleManager = FModuleManager::Get();
			for (const TCHAR* ModuleName : { TEXT("Messaging"), TEXT("UdpMessaging"), TEXT("SessionServices") })
			{
				if (ModuleManager.LoadModule(ModuleName) == nullptr)
				{
					StartError = FString::Printf(TEXT("Live trace control could not start: the %s module did not load."), ModuleName);
					OutError = StartError;
					return false;
				}
			}

			// The UDP processor thread starts only once the PostDefault loading phase is reported complete. Plugin
			// support is off, so these calls only record and broadcast the phases.
			IPluginManager& PluginManager = IPluginManager::Get();
			PluginManager.LoadModulesForEnabledPlugins(ELoadingPhase::PreDefault);
			PluginManager.LoadModulesForEnabledPlugins(ELoadingPhase::Default);
			PluginManager.LoadModulesForEnabledPlugins(ELoadingPhase::PostDefault);

			TSharedPtr<IMessageBus> Bus = IMessagingModule::Get().GetDefaultBus();
			if (!Bus.IsValid())
			{
				StartError = TEXT("Live trace control could not start: there is no default message bus.");
				OutError = StartError;
				return false;
			}

			// Created on the main thread (GameThread), so replies are queued as GameThread tasks. The controller keeps
			// only a weak reference to the bus: Messaging checks at exit that nothing still holds it.
			Controller = ITraceController::Create(Bus);
			Bus.Reset();
			StatusHandle = Controller->OnStatusReceived().AddRaw(this, &FLiveHost::HandleStatusReceived);
			SessionManager = FModuleManager::LoadModuleChecked<ISessionServicesModule>(TEXT("SessionServices")).GetSessionManager();

			McpLog(FString::Printf(TEXT("Live trace control: messaging started in %.0f ms"), (FPlatformTime::Seconds() - StartSeconds) * 1000.0));
			return true;
		}

		ITraceController& GetController() const
		{
			return *Controller;
		}

		/**
		 * Runs the GameThread queue and the core ticker until IsDone(), the timeout, or a cancel of the request; returns
		 * IsDone(). Each round starts with Tick(), which may send requests.
		 */
		bool Pump(double Seconds, TFunctionRef<void()> Tick, TFunctionRef<bool()> IsDone)
		{
			const double EndSeconds = FPlatformTime::Seconds() + Seconds;
			double LastTickSeconds = FPlatformTime::Seconds();
			for (;;)
			{
				Tick();
				FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
				ForgetDepartedInstances();
				const double NowSeconds = FPlatformTime::Seconds();
				FTSTicker::GetCoreTicker().Tick(static_cast<float>(NowSeconds - LastTickSeconds));
				LastTickSeconds = NowSeconds;

				if (IsDone())
				{
					return true;
				}
				// True once the client cancels the MCP request (FMcpServer): the response is dropped anyway.
				if (NowSeconds >= EndSeconds || UE::Tasks::FCancellationTokenScope::IsCurrentWorkCanceled())
				{
					return false;
				}
				FPlatformProcess::SleepNoStats(0.01f);
			}
		}

		bool FindStatus(const FGuid& InstanceId, FKnownStatus& OutStatus) const
		{
			FScopeLock Lock(&StatusLock);
			if (const FKnownStatus* Found = Known.Find(InstanceId))
			{
				OutStatus = *Found;
				return true;
			}
			return false;
		}

		/** The statuses that arrived within the last ActiveSeconds, ordered by instance id. */
		TArray<FKnownStatus> GetActiveStatuses() const
		{
			const double OldestSeconds = FPlatformTime::Seconds() - ActiveSeconds;
			TArray<FKnownStatus> Result;
			{
				FScopeLock Lock(&StatusLock);
				for (const TPair<FGuid, FKnownStatus>& Pair : Known)
				{
					if (Pair.Value.ReceivedSeconds >= OldestSeconds)
					{
						Result.Add(Pair.Value);
					}
				}
			}
			Result.Sort([](const FKnownStatus& A, const FKnownStatus& B) { return A.Status.InstanceId < B.Status.InstanceId; });
			return Result;
		}

		TSharedPtr<ISessionInstanceInfo> FindSessionInstance(const FGuid& InstanceId) const
		{
			return SessionManager.IsValid() ? SessionManager->GetInstance(InstanceId) : nullptr;
		}

		void Shutdown()
		{
			if (Controller.IsValid())
			{
				// Run the replies already queued, then release the controller and the session manager. Queued dispatch
				// tasks hold only weak references to their endpoints, so anything arriving later is dropped.
				Pump(0.1, []() {}, []() { return false; });
				Controller->OnStatusReceived().Remove(StatusHandle);
				Controller.Reset();
			}
			SessionManager.Reset();

			FScopeLock Lock(&StatusLock);
			Known.Empty();
		}

	private:
		/**
		 * Forgets the instances the controller has dropped (it drops one whose endpoint left the bus), so that a daemon
		 * that runs for days holds no more statuses than the controller does. Runs on the GameThread, where the controller
		 * changes its instances.
		 */
		void ForgetDepartedInstances()
		{
			if (!Controller.IsValid())
			{
				return;
			}
			TArray<FGuid> Departed;
			{
				FScopeLock Lock(&StatusLock);
				for (TMap<FGuid, FKnownStatus>::TIterator It = Known.CreateIterator(); It; ++It)
				{
					if (!Controller->HasAvailableInstance(It.Key()))
					{
						Departed.Add(It.Key());
						It.RemoveCurrent();
					}
				}
			}
			for (const FGuid& InstanceId : Departed)
			{
				McpLog(FString::Printf(TEXT("Live trace control: instance %s left"), *GuidToString(InstanceId)));
			}
		}

		/**
		 * Records the status and when each kind of update arrived. Runs on the GameThread, which processes the controller's
		 * replies; the controller broadcasts after it releases its lock.
		 */
		void HandleStatusReceived(const FTraceStatus& Status, FTraceStatus::EUpdateType UpdateType, ITraceControllerCommands& Commands)
		{
			const double NowSeconds = FPlatformTime::Seconds();
			const auto Has = [UpdateType](FTraceStatus::EUpdateType Part)
			{
				return (static_cast<uint8>(UpdateType) & static_cast<uint8>(Part)) != 0;
			};
			FScopeLock Lock(&StatusLock);
			FKnownStatus& Entry = Known.FindOrAdd(Status.InstanceId);
			Entry.Status = Status;
			Entry.ReceivedSeconds = NowSeconds;
			Entry.StatusSeconds = Has(FTraceStatus::EUpdateType::Status) ? NowSeconds : Entry.StatusSeconds;
			Entry.SettingsSeconds = Has(FTraceStatus::EUpdateType::Settings) ? NowSeconds : Entry.SettingsSeconds;
			// Every reply is reported as one kind of update, except the discovery reply: the controller reports it as a
			// status and a channel update, although it carries no channels, so only its status counts.
			if (UpdateType == FTraceStatus::EUpdateType::ChannelsDesc)
			{
				Entry.ChannelsDescSeconds = NowSeconds;
			}
			else if (UpdateType == FTraceStatus::EUpdateType::ChannelsStatus)
			{
				Entry.ChannelsStatusSeconds = NowSeconds;
			}
		}

		TSharedPtr<ITraceController> Controller;
		TSharedPtr<ISessionManager> SessionManager;
		FDelegateHandle StatusHandle;
		FString StartError;
		mutable FCriticalSection StatusLock;
		TMap<FGuid, FKnownStatus> Known;
	};

	TUniquePtr<FLiveHost> GHost;

	FLiveHost& GetHost()
	{
		if (!GHost.IsValid())
		{
			GHost = MakeUnique<FLiveHost>();
		}
		return *GHost;
	}

	/** Adds what the instance's session service reported, once it has answered. */
	void AddSessionFields(FJsonDomBuilder::FObject& Object, const TSharedPtr<ISessionInstanceInfo>& Session)
	{
		if (!Session.IsValid())
		{
			return;
		}
		Object.Set(TEXT("instance_name"), Session->GetInstanceName());
		if (const int32 ProcessId = ProcessIdFromInstanceName(Session->GetInstanceName()))
		{
			Object.Set(TEXT("pid"), static_cast<double>(ProcessId));
		}
		Object.Set(TEXT("device"), Session->GetDeviceName())
			.Set(TEXT("platform"), Session->GetPlatformName())
			.Set(TEXT("instance_type"), Session->GetInstanceType())
			.Set(TEXT("build_date"), Session->GetBuildDate())
			.Set(TEXT("changelist"), static_cast<double>(Session->GetEngineVersion()))
			.Set(TEXT("current_level"), Session->GetCurrentLevel())
			.Set(TEXT("play_has_begun"), Session->PlayHasBegun());
	}

	bool Matches(const FKnownStatus& Known, const TSharedPtr<ISessionInstanceInfo>& Session, const FGuid& InstanceId, int32 ProcessId)
	{
		if (InstanceId.IsValid() && Known.Status.InstanceId != InstanceId)
		{
			return false;
		}
		// A process id is unique on one computer only, and MessageBus reaches the processes of other computers too: the
		// instance name, <computer name>-<pid>, must be this computer's.
		return ProcessId == 0 || (Session.IsValid() && Session->GetInstanceName().Equals(
			FString::Printf(TEXT("%s-%d"), FPlatformProcess::ComputerName(), ProcessId), ESearchCase::IgnoreCase));
	}

} // namespace

void EnableInDaemon()
{
	bEnabledInDaemon = true;
	const FString Value = FPlatformMisc::GetEnvironmentVariable(TEXT("UNREAL_INSIGHTS_MCP_ENABLE_MESSAGING")).TrimStartAndEnd();
	bSwitchedOff = Value.Equals(TEXT("0")) || Value.Equals(TEXT("false"), ESearchCase::IgnoreCase)
		|| Value.Equals(TEXT("off"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("no"), ESearchCase::IgnoreCase);
}

FString GetUnavailableReason()
{
	if (!bEnabledInDaemon)
	{
		return TEXT("Live trace control runs in the daemon only: start the server with -mcp-proxy. The single-process server (no arguments) does not host MessageBus.");
	}
	if (bSwitchedOff)
	{
		// Logged on the first refused call: EnableInDaemon runs before the daemon's log is open.
		static bool bLogged = false;
		if (!bLogged)
		{
			bLogged = true;
			McpLog(TEXT("Live trace control is off (UNREAL_INSIGHTS_MCP_ENABLE_MESSAGING); the live tools are refused"));
		}
		return TEXT("Live trace control is switched off for this daemon (UNREAL_INSIGHTS_MCP_ENABLE_MESSAGING).");
	}
	return FString();
}

namespace
{
	/**
	 * Asks the instance for its status, settings and channel states about once a second until IsDone(what is known of
	 * it); false on the timeout or a cancel. Until the controller knows the instance it has no endpoint for it, so
	 * discovery goes out instead.
	 */
	bool AwaitStatus(FLiveHost& Host, const FGuid& InstanceId, double WaitSeconds, TFunctionRef<bool(const FKnownStatus&)> IsDone)
	{
		ITraceController& Controller = Host.GetController();
		double NextRequestSeconds = 0.0;
		return Host.Pump(WaitSeconds,
			[&Controller, &InstanceId, &NextRequestSeconds]()
			{
				const double NowSeconds = FPlatformTime::Seconds();
				if (NowSeconds >= NextRequestSeconds)
				{
					if (Controller.HasAvailableInstance(InstanceId))
					{
						Controller.WithInstance(InstanceId, [](const FTraceStatus&, ITraceControllerCommands& Commands)
						{
							Commands.SendStatusUpdateRequest();
							Commands.SendSettingsUpdateRequest();
							Commands.SendChannelUpdateRequest();
						});
					}
					else
					{
						Controller.SendDiscoveryRequest();
					}
					NextRequestSeconds = NowSeconds + RequestIntervalSeconds;
				}
			},
			[&Host, &InstanceId, &IsDone]()
			{
				FKnownStatus Known;
				return Host.FindStatus(InstanceId, Known) && IsDone(Known);
			});
	}

	FString NotAnsweredError(const FGuid& InstanceId, double WaitSeconds)
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s did not answer within %.1f s. trace_targets lists the instances that answer; a client needs -messaging (editors have it by default)."),
			*GuidToString(InstanceId), WaitSeconds));
	}

	/**
	 * What every tool on one instance does first: checks that the live tools can run here and that InstanceIdText is an
	 * instance id, starts messaging, and waits for the instance's status, settings and channel states, all requested
	 * after the call began. Returns the host, or null with the error JSON.
	 */
	FLiveHost* BeginInstanceCall(const FString& InstanceIdText, double WaitSeconds, FGuid& OutInstanceId, FKnownStatus& OutKnown, FString& OutError)
	{
		const FString Unavailable = GetUnavailableReason();
		if (!Unavailable.IsEmpty())
		{
			OutError = ErrorJson(Unavailable);
			return nullptr;
		}
		if (!FGuid::Parse(InstanceIdText, OutInstanceId) || !OutInstanceId.IsValid())
		{
			OutError = ErrorJson(FString::Printf(TEXT("'%s' is not an instance id"), *InstanceIdText));
			return nullptr;
		}
		FLiveHost& Host = GetHost();
		FString Error;
		if (!Host.EnsureMessaging(Error))
		{
			OutError = ErrorJson(Error);
			return nullptr;
		}
		const double AskedSeconds = FPlatformTime::Seconds();
		if (!AwaitStatus(Host, OutInstanceId, WaitSeconds, [AskedSeconds](const FKnownStatus& Known) { return Known.IsFreshSince(AskedSeconds); })
			|| !Host.FindStatus(OutInstanceId, OutKnown))
		{
			OutError = NotAnsweredError(OutInstanceId, WaitSeconds);
			return nullptr;
		}
		return &Host;
	}

	/** Sends a command to the instance; false when the controller no longer knows it. */
	bool SendCommand(FLiveHost& Host, const FGuid& InstanceId, TFunctionRef<void(ITraceControllerCommands&)> Command)
	{
		bool bSent = false;
		Host.GetController().WithInstance(InstanceId, [&Command, &bSent](const FTraceStatus&, ITraceControllerCommands& Commands)
		{
			Command(Commands);
			bSent = true;
		});
		return bSent;
	}

	FString InstanceLeftError(const FGuid& InstanceId)
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s left the bus before the command could be sent."), *GuidToString(InstanceId)));
	}

	/** A channel name as the controller matches it (HashName in TraceControllerCommands.cpp): upper case, without a plural s. */
	FString ChannelKey(FStringView Name)
	{
		FString Key(Name.EndsWith(TEXT('s')) ? Name.LeftChop(1) : Name);
		Key.ToUpperInline();
		return Key;
	}

	const FTraceStatus::FChannel* FindChannel(const FTraceStatus& Status, FStringView Name)
	{
		const FString Key = ChannelKey(Name);
		for (const TPair<uint32, FTraceStatus::FChannel>& Pair : Status.Channels)
		{
			if (ChannelKey(Pair.Value.Name) == Key)
			{
				return &Pair.Value;
			}
		}
		return nullptr;
	}

	const FTraceStatus::FChannelPreset* FindPreset(const FTraceStatus& Status, FStringView Name)
	{
		for (const FTraceStatus::FChannelPreset& Preset : Status.Settings.ChannelPresets)
		{
			if (Name.Equals(Preset.Name, ESearchCase::IgnoreCase))
			{
				return &Preset;
			}
		}
		return nullptr;
	}

	/**
	 * A channel name as the target's runtime matches the names a trace start enables (FChannel::FindChannel in TraceLog's
	 * Channel.cpp): trimmed, without a "Channel" suffix, in any case, without a trailing s or S. The controller, which
	 * trace_channels goes through, drops only a lowercase s (ChannelKey).
	 */
	FString RuntimeChannelKey(FStringView Name)
	{
		FString Key(Name.TrimStartAndEnd());
		if (Key.Len() > 7 && Key.EndsWith(TEXT("Channel"), ESearchCase::CaseSensitive))
		{
			Key.LeftChopInline(7);
		}
		if (Key.Len() > 0 && (Key[Key.Len() - 1] == TEXT('s') || Key[Key.Len() - 1] == TEXT('S')))
		{
			Key.LeftChopInline(1);
		}
		Key.ToUpperInline();
		return Key;
	}

	/** The channel the runtime enables for Name (RuntimeChannelKey), or null. */
	const FTraceStatus::FChannel* FindChannelAsRuntime(const FTraceStatus& Status, FStringView Name)
	{
		const FString Key = RuntimeChannelKey(Name);
		for (const TPair<uint32, FTraceStatus::FChannel>& Pair : Status.Channels)
		{
			if (RuntimeChannelKey(Pair.Value.Name) == Key)
			{
				return &Pair.Value;
			}
		}
		return nullptr;
	}

	/** The names of the enabled channels, sorted. */
	TArray<FString> EnabledChannelNames(const FTraceStatus& Status)
	{
		TArray<FString> Names;
		for (const TPair<uint32, FTraceStatus::FChannel>& Pair : Status.Channels)
		{
			if (Pair.Value.bEnabled)
			{
				Names.Add(Pair.Value.Name);
			}
		}
		Names.Sort();
		return Names;
	}

	FJsonDomBuilder::FArray ToJsonArray(const TArray<FString>& Strings)
	{
		FJsonDomBuilder::FArray Array;
		for (const FString& String : Strings)
		{
			Array.Add(String);
		}
		return Array;
	}

	/**
	 * Splits channel names into the channels that can be set (as the instance names them, presets expanded when
	 * bExpandPresets) and the unknown and read-only ones.
	 */
	void ClassifyChannels(const FTraceStatus& Status, const TArray<FString>& Names, bool bExpandPresets,
		TArray<FString>& OutSettable, TArray<FString>& OutUnknown, TArray<FString>& OutReadOnly)
	{
		const auto AddChannel = [&Status, &OutSettable, &OutReadOnly](FStringView Name)
		{
			const FTraceStatus::FChannel* Channel = FindChannel(Status, Name);
			if (Channel != nullptr)
			{
				(Channel->bReadOnly ? OutReadOnly : OutSettable).AddUnique(Channel->Name);
			}
			return Channel != nullptr;
		};
		for (const FString& Name : Names)
		{
			if (AddChannel(Name))
			{
				continue;
			}
			const FTraceStatus::FChannelPreset* Preset = bExpandPresets ? FindPreset(Status, Name) : nullptr;
			if (Preset == nullptr)
			{
				OutUnknown.AddUnique(Name);
				continue;
			}
			TArray<FString> Members;
			Preset->ChannelList.ParseIntoArray(Members, TEXT(","));
			for (FString& Member : Members)
			{
				Member.TrimStartAndEndInline();
				if (!Member.IsEmpty() && !AddChannel(Member))
				{
					OutUnknown.AddUnique(Member);
				}
			}
		}
	}

	/** trace_start's and trace_stop's word for where a trace goes, from the trace system status. */
	const TCHAR* DestinationName(FTraceStatus::ETraceSystemStatus Status)
	{
		switch (Status)
		{
		case FTraceStatus::ETraceSystemStatus::TracingToFile:
			return TEXT("file");
		case FTraceStatus::ETraceSystemStatus::TracingToServer:
			return TEXT("host");
		case FTraceStatus::ETraceSystemStatus::TracingToSecureNetwork:
			return TEXT("secure");
		case FTraceStatus::ETraceSystemStatus::TracingToCustomRelay:
			return TEXT("relay");
		default:
			return TEXT("unknown");
		}
	}

	/**
	 * Whether the session's process runs on this computer: its instance name is exactly <computer name>-<pid>, so a
	 * computer whose name only starts with this one's does not count. Unset until its session service has answered.
	 */
	TOptional<bool> IsOnThisComputer(const TSharedPtr<ISessionInstanceInfo>& Session)
	{
		if (!Session.IsValid())
		{
			return {};
		}
		const FString InstanceName = Session->GetInstanceName();
		const int32 ProcessId = ProcessIdFromInstanceName(InstanceName);
		return ProcessId != 0 && InstanceName.Equals(FString::Printf(TEXT("%s-%d"), FPlatformProcess::ComputerName(), ProcessId), ESearchCase::IgnoreCase);
	}

	/** Whether Name is Base with the timestamp that -tracefiletimestamps appends to a trace file's name: _YYYYMMDD_HHMMSS. */
	bool IsTimestampedName(FStringView Name, FStringView Base)
	{
		constexpr int32 SuffixLength = 16;
		if (Name.Len() != Base.Len() + SuffixLength || !Name.StartsWith(Base, ESearchCase::IgnoreCase))
		{
			return false;
		}
		const FStringView Suffix = Name.RightChop(Base.Len());
		for (int32 Index = 0; Index < SuffixLength; ++Index)
		{
			const bool bSeparator = Index == 0 || Index == 9;
			if (bSeparator ? Suffix[Index] != TEXT('_') : !FChar::IsDigit(Suffix[Index]))
			{
				return false;
			}
		}
		return true;
	}

	/** Whether a path starts with two separators: a network path on Windows. */
	bool IsNetworkPath(FStringView Path)
	{
		return Path.Len() >= 2 && FPathViews::IsSeparator(Path[0]) && FPathViews::IsSeparator(Path[1]);
	}

	/**
	 * Whether a trace file path names its folder in full on any target: a drive letter (X:/ or X:\) or a network path. A
	 * single leading slash is relative to the Profiling folder on a Windows target (FinalizeFilePath in
	 * TraceAuxiliary.cpp) and absolute elsewhere, so it does not count.
	 */
	bool IsFullTracePath(FStringView Path)
	{
		const bool bDrive = Path.Len() >= 3 && FChar::IsAlpha(Path[0]) && Path[1] == TEXT(':') && FPathViews::IsSeparator(Path[2]);
		return bDrive || IsNetworkPath(Path);
	}

	/**
	 * The folders a relative trace file path names at its end, which the endpoint's folder ends with wherever the target
	 * roots the path: the segments after the last "..", without "." and empty ones. "sub/run" gives {sub};
	 * "../traces/run" gives {traces}; "run" gives none.
	 */
	TArray<FString> TrailingFolders(FStringView Path)
	{
		TArray<FString> Segments;
		FString(FPathViews::GetPath(Path)).Replace(TEXT("\\"), TEXT("/")).ParseIntoArray(Segments, TEXT("/"));
		TArray<FString> Folders;
		for (const FString& Segment : Segments)
		{
			if (Segment == TEXT(".."))
			{
				Folders.Reset();
			}
			else if (Segment != TEXT("."))
			{
				Folders.Add(Segment);
			}
		}
		return Folders;
	}

	/** A folder path for comparing: forward slashes, relative segments collapsed, no trailing slash. */
	FString NormalizedFolder(FStringView Path)
	{
		FString Folder(Path);
		FPaths::NormalizeDirectoryName(Folder);
		FPaths::CollapseRelativeDirectories(Folder);
		return Folder;
	}

	/**
	 * Whether the trace the status reports is the one Request asked for: the same kind of destination, and its endpoint.
	 * The endpoint of a host is the host[:port] as given. That of a file is the native absolute path the target made of
	 * the path given (which names a file; the registry refuses a folder): the extension made .utrace, and the timestamp
	 * of -tracefiletimestamps appended to the name. A full path (IsFullTracePath, or on a Linux or Mac target a path with
	 * one leading slash) is compared with its whole folder; any other may go under the target's Profiling folder, which
	 * only the target knows, so then the endpoint's folder must end with the folders the path names (TrailingFolders).
	 */
	bool IsRequestedTrace(const FTraceStatus& Status, const FStartRequest& Request)
	{
		if (Request.Destination == EDestination::Host)
		{
			return Status.TraceSystemStatus == FTraceStatus::ETraceSystemStatus::TracingToServer
				&& Status.Endpoint.Equals(Request.Host, ESearchCase::IgnoreCase);
		}
		if (Status.TraceSystemStatus != FTraceStatus::ETraceSystemStatus::TracingToFile)
		{
			return false;
		}
		const FStringView RequestedName = FPathViews::GetBaseFilename(Request.Path);
		const FStringView TracedName = FPathViews::GetBaseFilename(Status.Endpoint);
		if (RequestedName.IsEmpty() || (!TracedName.Equals(RequestedName, ESearchCase::IgnoreCase) && !IsTimestampedName(TracedName, RequestedName)))
		{
			return false;
		}
		const FString TracedFolder = NormalizedFolder(FPathViews::GetPath(Status.Endpoint));
		// A single leading slash is relative to the Profiling folder on a Windows target only. The endpoint, the target's
		// native path, shows which kind of target it is: one leading slash, and no drive letter, on Linux and Mac.
		const auto HasOneLeadingSlash = [](FStringView Path)
		{
			return Path.Len() >= 1 && FPathViews::IsSeparator(Path[0]) && !IsNetworkPath(Path);
		};
		if (IsFullTracePath(Request.Path) || (HasOneLeadingSlash(Request.Path) && HasOneLeadingSlash(Status.Endpoint)))
		{
			return TracedFolder.Equals(NormalizedFolder(FPathViews::GetPath(Request.Path)), ESearchCase::IgnoreCase);
		}
		const FString RequestedFolders = FString::Join(TrailingFolders(Request.Path), TEXT("/"));
		return RequestedFolders.IsEmpty() || TracedFolder.EndsWith(TEXT("/") + RequestedFolders, ESearchCase::IgnoreCase);
	}

	enum class EFileState : uint8
	{
		/** This PC has no such file. */
		Missing,
		/** Its size has not changed for half a second. */
		Settled,
		/** Its size was still changing when the wait ended, or the request was cancelled. */
		StillChanging,
	};

	/**
	 * Waits until the file's size has not changed for half a second (half of WaitSeconds when that is shorter), up to
	 * WaitSeconds. The target closes a trace file before its status reports the trace stopped, so this only guards
	 * against a file system that shows the last writes late, such as a network share.
	 */
	EFileState AwaitFileSettled(FLiveHost& Host, const FString& Path, double WaitSeconds)
	{
		IFileManager& FileManager = IFileManager::Get();
		if (FileManager.FileSize(*Path) < 0)
		{
			return EFileState::Missing;
		}
		int64 LastSize = -1;
		double SameSizeSince = 0.0;
		const double SteadySeconds = FMath::Min(0.5, WaitSeconds / 2.0);
		const bool bSettled = Host.Pump(WaitSeconds, []() {},
			[&FileManager, &Path, &LastSize, &SameSizeSince, SteadySeconds]()
			{
				const int64 Size = FileManager.FileSize(*Path);
				const double NowSeconds = FPlatformTime::Seconds();
				if (Size != LastSize)
				{
					LastSize = Size;
					SameSizeSince = NowSeconds;
					return false;
				}
				return NowSeconds - SameSizeSince >= SteadySeconds;
			});
		return bSettled ? EFileState::Settled : EFileState::StillChanging;
	}

} // namespace

FString Targets(const FTargetsRequest& Request, bool& bOutIsError)
{
	bOutIsError = true;
	const FString Unavailable = GetUnavailableReason();
	if (!Unavailable.IsEmpty())
	{
		return ErrorJson(Unavailable);
	}
	FGuid InstanceId;
	// The zero GUID is rejected: InstanceId.IsValid() is what turns the filter on.
	if (!Request.InstanceId.IsEmpty() && (!FGuid::Parse(Request.InstanceId, InstanceId) || !InstanceId.IsValid()))
	{
		return ErrorJson(FString::Printf(TEXT("'%s' is not an instance id"), *Request.InstanceId));
	}
	FLiveHost& Host = GetHost();
	FString Error;
	if (!Host.EnsureMessaging(Error))
	{
		return ErrorJson(Error);
	}

	const bool bFiltered = InstanceId.IsValid() || Request.ProcessId != 0;
	if (Request.WaitSeconds > 0.0)
	{
		ITraceController& Controller = Host.GetController();
		double NextRequestSeconds = 0.0;
		Host.Pump(Request.WaitSeconds,
			[&Controller, &NextRequestSeconds]()
			{
				const double NowSeconds = FPlatformTime::Seconds();
				if (NowSeconds >= NextRequestSeconds)
				{
					// SendSettingsUpdateRequest reads controller state without its lock: safe here, on the thread that
					// processes the controller's replies.
					Controller.SendDiscoveryRequest();
					Controller.SendStatusUpdateRequest();
					Controller.SendSettingsUpdateRequest();
					Controller.SendChannelUpdateRequest();
					NextRequestSeconds = NowSeconds + RequestIntervalSeconds;
				}
			},
			[&Host, bFiltered, &InstanceId, &Request]()
			{
				if (!bFiltered)
				{
					return false;
				}
				for (const FKnownStatus& Known : Host.GetActiveStatuses())
				{
					const TSharedPtr<ISessionInstanceInfo> Session = Host.FindSessionInstance(Known.Status.InstanceId);
					if (Session.IsValid() && Known.HasSettings() && Known.HasChannels() && Matches(Known, Session, InstanceId, Request.ProcessId))
					{
						return true;
					}
				}
				return false;
			});
	}

	const double NowSeconds = FPlatformTime::Seconds();
	FJsonDomBuilder::FArray Instances;
	for (const FKnownStatus& Known : Host.GetActiveStatuses())
	{
		const TSharedPtr<ISessionInstanceInfo> Session = Host.FindSessionInstance(Known.Status.InstanceId);
		if (!Matches(Known, Session, InstanceId, Request.ProcessId))
		{
			continue;
		}
		const FTraceStatus& Status = Known.Status;
		FJsonDomBuilder::FObject Instance;
		Instance.Set(TEXT("instance_id"), GuidToString(Status.InstanceId))
			.Set(TEXT("session_id"), GuidToString(Status.SessionId));
		AddSessionFields(Instance, Session);
		Instance.Set(TEXT("trace_system_status"), TraceSystemStatusToString(Status.TraceSystemStatus))
			.Set(TEXT("is_tracing"), Status.bIsTracing)
			.Set(TEXT("is_paused"), Status.bIsPaused)
			.Set(TEXT("endpoint"), Status.Endpoint)
			.Set(TEXT("trace_guid"), GuidToString(Status.TraceGuid));
		if (Known.HasSettings())
		{
			Instance.Set(TEXT("tail_size_bytes"), static_cast<double>(Status.Settings.TailSizeBytes));
		}
		if (Known.HasChannels())
		{
			Instance.Set(TEXT("enabled_channel_count"), static_cast<double>(CountEnabledChannels(Status)));
		}
		Instance.Set(TEXT("last_seen_s"), FMath::RoundToDouble((NowSeconds - Known.ReceivedSeconds) * 10.0) / 10.0);
		Instances.Add(Instance);
	}

	bOutIsError = false;
	return FJsonDomBuilder::FObject()
		.Set(TEXT("wait_s"), Request.WaitSeconds)
		.Set(TEXT("instances"), Instances)
		.ToString<TCondensedJsonPrintPolicy>();
}

FString TargetStatus(const FString& InstanceIdText, double WaitSeconds, bool& bOutIsError)
{
	bOutIsError = true;
	FGuid InstanceId;
	FKnownStatus Known;
	FString Error;
	const FLiveHost* Host = BeginInstanceCall(InstanceIdText, WaitSeconds, InstanceId, Known, Error);
	if (Host == nullptr)
	{
		return Error;
	}

	const FTraceStatus& Status = Known.Status;
	FJsonDomBuilder::FArray Presets;
	for (const FTraceStatus::FChannelPreset& Preset : Status.Settings.ChannelPresets)
	{
		Presets.Add(FJsonDomBuilder::FObject()
			.Set(TEXT("name"), Preset.Name)
			.Set(TEXT("channels"), Preset.ChannelList)
			.Set(TEXT("read_only"), Preset.bIsReadOnly));
	}
	FJsonDomBuilder::FArray Capabilities;
	for (const FTraceStatus::FCapability& Capability : Status.Settings.Capabilities)
	{
		Capabilities.Add(Capability.Name);
	}
	TArray<FTraceStatus::FChannel> SortedChannels;
	Status.Channels.GenerateValueArray(SortedChannels);
	SortedChannels.Sort([](const FTraceStatus::FChannel& A, const FTraceStatus::FChannel& B) { return A.Name < B.Name; });
	FJsonDomBuilder::FArray Channels;
	for (const FTraceStatus::FChannel& Channel : SortedChannels)
	{
		Channels.Add(FJsonDomBuilder::FObject()
			.Set(TEXT("name"), Channel.Name)
			.Set(TEXT("description"), Channel.Description)
			.Set(TEXT("enabled"), Channel.bEnabled)
			.Set(TEXT("read_only"), Channel.bReadOnly));
	}

	FJsonDomBuilder::FObject Result;
	Result.Set(TEXT("instance_id"), GuidToString(Status.InstanceId))
		.Set(TEXT("session_id"), GuidToString(Status.SessionId));
	AddSessionFields(Result, Host->FindSessionInstance(InstanceId));
	Result.Set(TEXT("trace_system_status"), TraceSystemStatusToString(Status.TraceSystemStatus))
		.Set(TEXT("is_tracing"), Status.bIsTracing)
		.Set(TEXT("is_paused"), Status.bIsPaused)
		.Set(TEXT("stat_named_events"), Status.bAreStatNamedEventsEnabled)
		.Set(TEXT("endpoint"), Status.Endpoint)
		.Set(TEXT("session_guid"), GuidToString(Status.SessionGuid))
		.Set(TEXT("trace_guid"), GuidToString(Status.TraceGuid))
		.Set(TEXT("settings"), FJsonDomBuilder::FObject()
			.Set(TEXT("use_worker_thread"), Status.Settings.bUseWorkerThread)
			.Set(TEXT("use_important_cache"), Status.Settings.bUseImportantCache)
			.Set(TEXT("tail_size_bytes"), static_cast<double>(Status.Settings.TailSizeBytes))
			.Set(TEXT("presets"), Presets)
			.Set(TEXT("capabilities"), Capabilities))
		.Set(TEXT("channels"), Channels)
		.Set(TEXT("stats"), FJsonDomBuilder::FObject()
			.Set(TEXT("bytes_sent"), static_cast<double>(Status.Stats.BytesSent))
			.Set(TEXT("bytes_traced"), static_cast<double>(Status.Stats.BytesTraced))
			.Set(TEXT("memory_used"), static_cast<double>(Status.Stats.MemoryUsed))
			.Set(TEXT("cache_allocated"), static_cast<double>(Status.Stats.CacheAllocated))
			.Set(TEXT("cache_used"), static_cast<double>(Status.Stats.CacheUsed))
			.Set(TEXT("cache_waste"), static_cast<double>(Status.Stats.CacheWaste)));

	bOutIsError = false;
	return Result.ToString<TCondensedJsonPrintPolicy>();
}

FString Start(const FStartRequest& Request, bool& bOutIsError)
{
	bOutIsError = true;
	FGuid InstanceId;
	FKnownStatus Before;
	FString Error;
	FLiveHost* Host = BeginInstanceCall(Request.InstanceId, Request.WaitSeconds, InstanceId, Before, Error);
	if (Host == nullptr)
	{
		return Error;
	}
	if (Before.Status.TraceSystemStatus == FTraceStatus::ETraceSystemStatus::NotAvailable)
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s has trace compiled out: it cannot trace."), *GuidToString(InstanceId)));
	}
	// The runtime ignores a second start without a reply.
	if (Before.Status.bIsTracing)
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s is already tracing (destination %s, endpoint %s). A process takes one trace at a time; trace_stop ends it."),
			*GuidToString(InstanceId), DestinationName(Before.Status.TraceSystemStatus), *Before.Status.Endpoint));
	}

	// The names go to the runtime, which resolves presets first and matches channels its own way. ToEnable: the channels
	// the start turns on (those requested and the members of the presets requested); Unknown and ReadOnly: the names, the
	// presets' members included, that it cannot turn on.
	TArray<FString> Unknown;
	TArray<FString> ReadOnly;
	TArray<FString> ToEnable;
	const auto AddChannel = [&Before, &Unknown, &ReadOnly, &ToEnable](const FString& Name)
	{
		const FTraceStatus::FChannel* Channel = FindChannelAsRuntime(Before.Status, Name);
		if (Channel == nullptr)
		{
			Unknown.AddUnique(Name);
		}
		else
		{
			(Channel->bReadOnly ? ReadOnly : ToEnable).AddUnique(Channel->Name);
		}
	};
	for (const FString& Name : Request.Channels)
	{
		const FTraceStatus::FChannelPreset* Preset = FindPreset(Before.Status, Name);
		if (Preset == nullptr)
		{
			AddChannel(Name);
			continue;
		}
		TArray<FString> Members;
		Preset->ChannelList.ParseIntoArray(Members, TEXT(","));
		for (FString& Member : Members)
		{
			Member.TrimStartAndEndInline();
			if (!Member.IsEmpty())
			{
				AddChannel(Member);
			}
		}
	}
	const TArray<FString> EnabledBefore = EnabledChannelNames(Before.Status);
	const FString Channels = FString::Join(Request.Channels, TEXT(","));
	const double SentSeconds = FPlatformTime::Seconds();
	const bool bSent = SendCommand(*Host, InstanceId, [&Request, &Channels](ITraceControllerCommands& Commands)
	{
		if (Request.Destination == EDestination::File)
		{
			Commands.File(Request.Path, Channels, !Request.bIncludeHistory, Request.bTruncate);
		}
		else
		{
			Commands.Send(Request.Host, Channels, !Request.bIncludeHistory);
		}
	});
	if (!bSent)
	{
		return InstanceLeftError(InstanceId);
	}

	// The channel states count once they show every channel the start turns on: a reply to a request sent before the
	// start can still arrive after it, and when it does, it shows those channels as they were. The replies carry nothing
	// that dates the request, and the start changes no other channel, so this holds whatever order they arrive in.
	bool bTracingSeen = false;
	FTraceStatus::ETraceSystemStatus TracedTo = FTraceStatus::ETraceSystemStatus::NotAvailable;
	FString TracedEndpoint;
	const bool bConfirmed = AwaitStatus(*Host, InstanceId, Request.WaitSeconds,
		[SentSeconds, &ToEnable, &bTracingSeen, &TracedTo, &TracedEndpoint](const FKnownStatus& Known)
		{
			if (!Known.IsFreshSince(SentSeconds) || !Known.Status.bIsTracing)
			{
				return false;
			}
			bTracingSeen = true;
			TracedTo = Known.Status.TraceSystemStatus;
			TracedEndpoint = Known.Status.Endpoint;
			for (const FString& Name : ToEnable)
			{
				const FTraceStatus::FChannel* Channel = FindChannel(Known.Status, Name);
				if (Channel == nullptr || !Channel->bEnabled)
				{
					return false;
				}
			}
			return true;
		});
	FKnownStatus After;
	Host->FindStatus(InstanceId, After);
	if (!bTracingSeen)
	{
		FString Message = FString::Printf(TEXT("Instance %s did not report a trace within %.1f s of the start. Its log says why, for example a file it could not create or a server it could not reach."),
			*GuidToString(InstanceId), Request.WaitSeconds);
		if (!Request.Channels.IsEmpty())
		{
			TArray<FString> NowOn;
			for (const FString& Name : EnabledChannelNames(After.Status))
			{
				if (!EnabledBefore.Contains(Name))
				{
					NowOn.Add(Name);
				}
			}
			Message += TEXT(" The runtime turns the requested channels on before it connects, so they may be on now");
			Message += NowOn.IsEmpty() ? FString() : FString::Printf(TEXT(" (on: %s)"), *FString::Join(NowOn, TEXT(", ")));
			Message += TEXT("; trace_channels turns channels off.");
		}
		return ErrorJson(Message);
	}
	if (!After.Status.bIsTracing)
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s started a trace (destination %s, endpoint %s) that ended within %.1f s of the start. Its log says why, for example a server that closed the connection or a full disk."),
			*GuidToString(InstanceId), DestinationName(TracedTo), *TracedEndpoint, Request.WaitSeconds));
	}
	// Between the check above and the command, another controller can start a trace, and the runtime then ignores this
	// start without a reply.
	if (!IsRequestedTrace(After.Status, Request))
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s is tracing, but not to the destination asked for (destination %s, endpoint %s): another controller started a trace first. trace_stop ends it."),
			*GuidToString(InstanceId), DestinationName(After.Status.TraceSystemStatus), *After.Status.Endpoint));
	}

	const TArray<FString> EnabledAfter = EnabledChannelNames(After.Status);
	TArray<FString> NewlyEnabled;
	for (const FString& Name : EnabledAfter)
	{
		if (!EnabledBefore.Contains(Name))
		{
			NewlyEnabled.Add(Name);
		}
	}
	FJsonDomBuilder::FObject Result;
	Result.Set(TEXT("instance_id"), GuidToString(InstanceId))
		.Set(TEXT("is_tracing"), true)
		.Set(TEXT("is_paused"), After.Status.bIsPaused)
		.Set(TEXT("destination"), DestinationName(After.Status.TraceSystemStatus))
		.Set(TEXT("endpoint"), After.Status.Endpoint)
		.Set(TEXT("trace_guid"), GuidToString(After.Status.TraceGuid))
		.Set(TEXT("include_history"), Request.bIncludeHistory)
		.Set(TEXT("enabled_channels"), ToJsonArray(EnabledAfter))
		.Set(TEXT("newly_enabled_channels"), ToJsonArray(NewlyEnabled));
	if (!Unknown.IsEmpty())
	{
		Result.Set(TEXT("unknown_channels"), ToJsonArray(Unknown));
	}
	if (!ReadOnly.IsEmpty())
	{
		Result.Set(TEXT("read_only_channels"), ToJsonArray(ReadOnly));
	}
	TArray<FString> Warnings;
	if (!bConfirmed)
	{
		Warnings.Add(TEXT("The channel states did not show the requested channels on within wait_s, so the channel lists may be from before the start."));
	}
	if (After.Status.bIsPaused)
	{
		// A trace that ended without a stop (a dropped connection) leaves the process paused.
		Warnings.Add(TEXT("The process is paused, so the channels it muted stay off in this trace until trace_resume."));
	}
	if (!Warnings.IsEmpty())
	{
		Result.Set(TEXT("warning"), FString::Join(Warnings, TEXT(" ")));
	}
	bOutIsError = false;
	return Result.ToString<TCondensedJsonPrintPolicy>();
}

FString Stop(const FStopRequest& Request, bool& bOutIsError)
{
	bOutIsError = true;
	FGuid InstanceId;
	FKnownStatus Before;
	FString Error;
	FLiveHost* Host = BeginInstanceCall(Request.InstanceId, Request.WaitSeconds, InstanceId, Before, Error);
	if (Host == nullptr)
	{
		return Error;
	}
	if (!Before.Status.bIsTracing)
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s is not tracing (trace system status %s): there is no trace to stop."),
			*GuidToString(InstanceId), TraceSystemStatusToString(Before.Status.TraceSystemStatus)));
	}

	const FString Endpoint = Before.Status.Endpoint;
	const FTraceStatus::ETraceSystemStatus TracedTo = Before.Status.TraceSystemStatus;
	const bool bWasPaused = Before.Status.bIsPaused;
	const double SentSeconds = FPlatformTime::Seconds();
	if (!SendCommand(*Host, InstanceId, [](ITraceControllerCommands& Commands) { Commands.Stop(); }))
	{
		return InstanceLeftError(InstanceId);
	}
	if (!AwaitStatus(*Host, InstanceId, Request.WaitSeconds,
		[SentSeconds](const FKnownStatus& Known) { return Known.IsFreshSince(SentSeconds) && !Known.Status.bIsTracing; }))
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s still reported its trace %.1f s after the stop."), *GuidToString(InstanceId), Request.WaitSeconds));
	}

	FJsonDomBuilder::FObject Result;
	Result.Set(TEXT("instance_id"), GuidToString(InstanceId))
		.Set(TEXT("stopped"), true)
		.Set(TEXT("destination"), DestinationName(TracedTo))
		.Set(TEXT("endpoint"), Endpoint);
	const TOptional<bool> bOnThisComputer = IsOnThisComputer(Host->FindSessionInstance(InstanceId));
	if (bOnThisComputer.IsSet())
	{
		Result.Set(TEXT("on_this_computer"), bOnThisComputer.GetValue());
	}
	Result.Set(TEXT("is_tracing"), false);
	if (bWasPaused)
	{
		// FTraceAuxiliaryImpl::Stop empties the paused channel set without turning those channels back on.
		Result.Set(TEXT("was_paused"), true)
			.Set(TEXT("warning"), TEXT("The trace was paused. The runtime forgets the paused channels when a trace stops, so they stay off; trace_channels turns them back on."));
	}

	if (!Request.DisableChannels.IsEmpty())
	{
		FKnownStatus Stopped;
		Host->FindStatus(InstanceId, Stopped);
		TArray<FString> Disable;
		TArray<FString> Unknown;
		TArray<FString> ReadOnly;
		ClassifyChannels(Stopped.Status, Request.DisableChannels, false, Disable, Unknown, ReadOnly);
		if (!Disable.IsEmpty())
		{
			const double DisableSeconds = FPlatformTime::Seconds();
			if (!SendCommand(*Host, InstanceId, [&Disable](ITraceControllerCommands& Commands) { Commands.SetChannels(TArray<FString>(), Disable); }))
			{
				Result.Set(TEXT("disable_error"), TEXT("The instance left the bus before the channels could be turned off."));
			}
			else if (!AwaitStatus(*Host, InstanceId, Request.WaitSeconds,
				[DisableSeconds, &Disable](const FKnownStatus& Known)
				{
					if (!Known.IsFreshSince(DisableSeconds))
					{
						return false;
					}
					for (const FString& Name : Disable)
					{
						const FTraceStatus::FChannel* Channel = FindChannel(Known.Status, Name);
						if (Channel != nullptr && Channel->bEnabled)
						{
							return false;
						}
					}
					return true;
				}))
			{
				Result.Set(TEXT("disable_error"), FString::Printf(TEXT("Some of the channels were still on %.1f s after the request."), Request.WaitSeconds));
			}
		}
		Result.Set(TEXT("disabled_channels"), ToJsonArray(Disable));
		if (!Unknown.IsEmpty())
		{
			Result.Set(TEXT("unknown_channels"), ToJsonArray(Unknown));
		}
		if (!ReadOnly.IsEmpty())
		{
			Result.Set(TEXT("read_only_channels"), ToJsonArray(ReadOnly));
		}
	}

	if (Request.OpenTraceFile)
	{
		FString OpenError;
		if (TracedTo != FTraceStatus::ETraceSystemStatus::TracingToFile)
		{
			OpenError = Endpoint.IsEmpty()
				? FString(TEXT("Only a trace to a file can be opened so far, and the target's status does not say where this one went."))
				: FString::Printf(TEXT("Only a trace to a file can be opened so far; this one went to %s (%s)."), DestinationName(TracedTo), *Endpoint);
		}
		// A file at the same path on this PC is the trace only when the target runs here, or the path is a network one.
		else if (!bOnThisComputer.Get(false) && !IsNetworkPath(Endpoint))
		{
			OpenError = bOnThisComputer.IsSet()
				? FString::Printf(TEXT("The trace is a file on the target's computer (%s), which this PC cannot read."), *Endpoint)
				: FString::Printf(TEXT("The target has not said which computer it runs on yet, so the trace file %s is not opened: a file at that path on this PC could be another one. trace_open opens it."), *Endpoint);
		}
		else if (const EFileState FileState = AwaitFileSettled(*Host, Endpoint, Request.WaitSeconds); FileState == EFileState::Missing)
		{
			OpenError = FString::Printf(TEXT("This PC has no file %s."), *Endpoint);
		}
		else if (FileState == EFileState::StillChanging)
		{
			// A file that is still growing could load cut short.
			OpenError = FString::Printf(TEXT("The trace file %s was still being written %.1f s after the stop; trace_open it once its size stops changing."),
				*Endpoint, Request.WaitSeconds);
		}
		else
		{
			FString Opened;
			TSharedPtr<FJsonValue> OpenedJson;
			if (!Request.OpenTraceFile(Endpoint, Opened))
			{
				// trace_open answers {"error": ...}; its text, not the JSON.
				TSharedPtr<FJsonObject> OpenErrorJson;
				FString OpenErrorText;
				OpenError = FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Opened), OpenErrorJson) && OpenErrorJson.IsValid()
					&& OpenErrorJson->TryGetStringField(TEXT("error"), OpenErrorText) ? OpenErrorText : Opened;
			}
			else if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Opened), OpenedJson) && OpenedJson.IsValid())
			{
				Result.Set(TEXT("opened"), OpenedJson);
			}
			else
			{
				Result.Set(TEXT("opened"), Opened);
			}
		}
		if (!OpenError.IsEmpty())
		{
			Result.Set(TEXT("open_error"), OpenError);
		}
	}
	bOutIsError = false;
	return Result.ToString<TCondensedJsonPrintPolicy>();
}

FString ControllerChannelKey(const FString& Name)
{
	return ChannelKey(Name);
}

FString SetChannels(const FChannelsRequest& Request, bool& bOutIsError)
{
	bOutIsError = true;
	FGuid InstanceId;
	FKnownStatus Before;
	FString Error;
	FLiveHost* Host = BeginInstanceCall(Request.InstanceId, Request.WaitSeconds, InstanceId, Before, Error);
	if (Host == nullptr)
	{
		return Error;
	}

	TArray<FString> Enable;
	TArray<FString> Disable;
	TArray<FString> Unknown;
	TArray<FString> ReadOnly;
	ClassifyChannels(Before.Status, Request.Enable, true, Enable, Unknown, ReadOnly);
	ClassifyChannels(Before.Status, Request.Disable, false, Disable, Unknown, ReadOnly);
	// A preset in Enable can name a channel that Disable names too: the explicit disable wins.
	Enable.RemoveAll([&Disable](const FString& Name) { return Disable.Contains(Name); });
	if (Enable.IsEmpty() && Disable.IsEmpty())
	{
		return ErrorJson(FString::Printf(TEXT("Nothing to change on instance %s: unknown channels [%s], read-only channels [%s]. trace_target_status lists the channels."),
			*GuidToString(InstanceId), *FString::Join(Unknown, TEXT(", ")), *FString::Join(ReadOnly, TEXT(", "))));
	}

	const double SentSeconds = FPlatformTime::Seconds();
	if (!SendCommand(*Host, InstanceId, [&Enable, &Disable](ITraceControllerCommands& Commands) { Commands.SetChannels(Enable, Disable); }))
	{
		return InstanceLeftError(InstanceId);
	}
	const auto IsApplied = [&Enable, &Disable](const FTraceStatus& Status)
	{
		for (const FString& Name : Enable)
		{
			const FTraceStatus::FChannel* Channel = FindChannel(Status, Name);
			if (Channel == nullptr || !Channel->bEnabled)
			{
				return false;
			}
		}
		for (const FString& Name : Disable)
		{
			const FTraceStatus::FChannel* Channel = FindChannel(Status, Name);
			if (Channel != nullptr && Channel->bEnabled)
			{
				return false;
			}
		}
		return true;
	};
	const bool bApplied = AwaitStatus(*Host, InstanceId, Request.WaitSeconds,
		[SentSeconds, &IsApplied](const FKnownStatus& Known) { return Known.IsFreshSince(SentSeconds) && IsApplied(Known.Status); });

	FKnownStatus After;
	Host->FindStatus(InstanceId, After);
	TArray<FString> Sent = Enable;
	Sent.Append(Disable);
	Sent.Sort();
	FJsonDomBuilder::FArray States;
	TArray<FString> StateTexts;
	for (const FString& Name : Sent)
	{
		const FTraceStatus::FChannel* Channel = FindChannel(After.Status, Name);
		const bool bEnabled = Channel != nullptr && Channel->bEnabled;
		States.Add(FJsonDomBuilder::FObject().Set(TEXT("name"), Name).Set(TEXT("enabled"), bEnabled));
		StateTexts.Add(FString::Printf(TEXT("%s %s"), *Name, bEnabled ? TEXT("on") : TEXT("off")));
	}
	if (!bApplied)
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s did not confirm the channels within %.1f s (%s)."),
			*GuidToString(InstanceId), Request.WaitSeconds, *FString::Join(StateTexts, TEXT(", "))));
	}

	FJsonDomBuilder::FObject Result;
	Result.Set(TEXT("instance_id"), GuidToString(InstanceId))
		.Set(TEXT("channels"), States)
		.Set(TEXT("enabled_channel_count"), static_cast<double>(CountEnabledChannels(After.Status)));
	if (!Unknown.IsEmpty())
	{
		Result.Set(TEXT("unknown_channels"), ToJsonArray(Unknown));
	}
	if (!ReadOnly.IsEmpty())
	{
		Result.Set(TEXT("read_only_channels"), ToJsonArray(ReadOnly));
	}
	bOutIsError = false;
	return Result.ToString<TCondensedJsonPrintPolicy>();
}

FString PauseOrResume(const FString& InstanceIdText, bool bPause, double WaitSeconds, bool& bOutIsError)
{
	bOutIsError = true;
	FGuid InstanceId;
	FKnownStatus Before;
	FString Error;
	FLiveHost* Host = BeginInstanceCall(InstanceIdText, WaitSeconds, InstanceId, Before, Error);
	if (Host == nullptr)
	{
		return Error;
	}

	FKnownStatus After = Before;
	// A second pause would save the muted channel set as the one to restore, and resume could not bring the channels back.
	const bool bChange = Before.Status.bIsPaused != bPause;
	// Pausing mutes the channels whether or not a trace runs: without one, a later trace_start would record none of them.
	// Resume stays open to a process that is not tracing: a trace that ended without a stop (a dropped connection) leaves
	// it paused.
	if (bPause && !Before.Status.bIsTracing)
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s is not tracing: there is no trace to pause. %s"), *GuidToString(InstanceId),
			Before.Status.bIsPaused
				? TEXT("It is paused already, as a trace that ended without a stop leaves it; trace_resume turns its channels back on.")
				: TEXT("trace_channels turns channels off.")));
	}
	// The runtime saves the enabled channels as the set to restore, and reports itself paused only when that set has some.
	if (bChange && bPause && EnabledChannelNames(Before.Status).IsEmpty())
	{
		return ErrorJson(FString::Printf(TEXT("Instance %s has no channel on: there is nothing to pause."), *GuidToString(InstanceId)));
	}
	if (bChange)
	{
		const double SentSeconds = FPlatformTime::Seconds();
		if (!SendCommand(*Host, InstanceId, [bPause](ITraceControllerCommands& Commands) { bPause ? Commands.Pause() : Commands.Resume(); }))
		{
			return InstanceLeftError(InstanceId);
		}
		if (!AwaitStatus(*Host, InstanceId, WaitSeconds,
			[SentSeconds, bPause](const FKnownStatus& Known) { return Known.IsFreshSince(SentSeconds) && Known.Status.bIsPaused == bPause; })
			|| !Host->FindStatus(InstanceId, After))
		{
			return ErrorJson(FString::Printf(TEXT("Instance %s did not report itself %s within %.1f s."),
				*GuidToString(InstanceId), bPause ? TEXT("paused") : TEXT("resumed"), WaitSeconds));
		}
	}
	bOutIsError = false;
	return FJsonDomBuilder::FObject()
		.Set(TEXT("instance_id"), GuidToString(InstanceId))
		.Set(TEXT("is_paused"), After.Status.bIsPaused)
		.Set(TEXT("is_tracing"), After.Status.bIsTracing)
		.Set(TEXT("changed"), bChange)
		.ToString<TCondensedJsonPrintPolicy>();
}

namespace
{
	/**
	 * Sends a command whose effect no status shows (a bookmark, a screenshot), and warns when the channel that records
	 * it is missing or off.
	 */
	FString SendUnconfirmed(const FString& InstanceIdText, double WaitSeconds, const TCHAR* ChannelName, const TCHAR* What,
		TFunctionRef<void(ITraceControllerCommands&)> Command, bool& bOutIsError)
	{
		bOutIsError = true;
		FGuid InstanceId;
		FKnownStatus Known;
		FString Error;
		FLiveHost* Host = BeginInstanceCall(InstanceIdText, WaitSeconds, InstanceId, Known, Error);
		if (Host == nullptr)
		{
			return Error;
		}
		if (!SendCommand(*Host, InstanceId, Command))
		{
			return InstanceLeftError(InstanceId);
		}
		FJsonDomBuilder::FObject Result;
		Result.Set(TEXT("instance_id"), GuidToString(InstanceId))
			.Set(TEXT("sent"), true)
			.Set(TEXT("is_tracing"), Known.Status.bIsTracing);
		const FTraceStatus::FChannel* Channel = FindChannel(Known.Status, ChannelName);
		if (Channel == nullptr)
		{
			Result.Set(TEXT("warning"), FString::Printf(TEXT("This process has no %s channel, so the %s is not recorded."), ChannelName, What));
		}
		else if (!Channel->bEnabled)
		{
			Result.Set(TEXT("warning"), FString::Printf(TEXT("The %s channel is off, so the %s is not recorded; trace_channels enables it."), *Channel->Name, What));
		}
		bOutIsError = false;
		return Result.ToString<TCondensedJsonPrintPolicy>();
	}

} // namespace

FString Bookmark(const FString& InstanceId, const FString& Label, double WaitSeconds, bool& bOutIsError)
{
	return SendUnconfirmed(InstanceId, WaitSeconds, TEXT("Bookmark"), TEXT("bookmark"),
		[&Label](ITraceControllerCommands& Commands) { Commands.Bookmark(Label); }, bOutIsError);
}

FString Screenshot(const FString& InstanceId, const FString& Name, bool bShowUI, double WaitSeconds, bool& bOutIsError)
{
	return SendUnconfirmed(InstanceId, WaitSeconds, TEXT("Screenshot"), TEXT("screenshot"),
		[&Name, bShowUI](ITraceControllerCommands& Commands) { Commands.Screenshot(Name, bShowUI); }, bOutIsError);
}

void Shutdown()
{
	if (GHost.IsValid())
	{
		GHost->Shutdown();
		GHost.Reset();
	}
}

} // namespace UE::InsightsMCP::LiveTrace
