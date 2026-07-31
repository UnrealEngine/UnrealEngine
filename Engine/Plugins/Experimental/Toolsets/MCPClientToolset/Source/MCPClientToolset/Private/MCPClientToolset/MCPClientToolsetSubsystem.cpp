// Copyright Epic Games, Inc. All Rights Reserved.

#include "MCPClientToolset/MCPClientToolsetSubsystem.h"

#include "MCPClientToolset/MCPClientToolset.h"
#include "MCPClientToolset/MCPToolsetSettings.h"
#include "Module.h"
#include "Subsystems/SubsystemCollection.h"
#include "ToolsetRegistry/ToolsetRegistrySubsystem.h"

bool UMCPClientToolsetSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// MCP-client connections for editor tooling; not used in commandlets.
	return !IsRunningCommandlet() && Super::ShouldCreateSubsystem(Outer);
}

void UMCPClientToolsetSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// Ensure ToolsetRegistrySubsystem is initialized before we try to register into it.
	Collection.InitializeDependency<UToolsetRegistrySubsystem>();

	const UMCPToolsetSettings* Settings = GetDefault<UMCPToolsetSettings>();
	if (!Settings)
	{
		return;
	}

	for (const FMCPServerConfig& ServerConfig : Settings->MCPServers)
	{
		if (!ServerConfig.bEnabled || ServerConfig.Name.IsEmpty() || !ServerConfig.HasEndpoint())
		{
			continue;
		}

		TryConnectToolset(ServerConfig);
	}
}

void UMCPClientToolsetSubsystem::TryConnectToolset(const FMCPServerConfig& ServerConfig)
{
	using FMCPConfig = UE::ToolsetRegistry::FMCPClientToolset::FConfig;
	FMCPConfig MCPConfig;
	MCPConfig.Name            = ServerConfig.Name;
	MCPConfig.Description     = ServerConfig.Description;
	MCPConfig.ServerUrl       = ServerConfig.ServerUrl;
	MCPConfig.ApiKey          = ServerConfig.ApiKey;
	MCPConfig.ExePath         = ServerConfig.ExePath;
	MCPConfig.Args            = ServerConfig.Args;
	switch (ServerConfig.Transport)
	{
	case EMCPTransport::Stdio:          MCPConfig.Transport = FMCPConfig::ETransport::Stdio;          break;
	case EMCPTransport::StreamableHTTP: MCPConfig.Transport = FMCPConfig::ETransport::StreamableHTTP; break;
	default:                            MCPConfig.Transport = FMCPConfig::ETransport::SSE;            break;
	}
	// OAuth is an auth choice orthogonal to transport, but only the HTTP transports run the OAuth flow.
	MCPConfig.bOAuth          = (ServerConfig.Transport != EMCPTransport::Stdio && ServerConfig.Auth == EMCPAuth::OAuth2);
	MCPConfig.OAuthClientId   = ServerConfig.OAuthClientId;
	MCPConfig.OAuthScope      = ServerConfig.OAuthScope;
	MCPConfig.OAuthCallbackPort = ServerConfig.OAuthCallbackPort;

	TWeakObjectPtr<UMCPClientToolsetSubsystem> WeakThis(this);
	const uint64 Generation = NextGeneration;
	FConnectionState& State = Connections.FindOrAdd(ServerConfig.Name);
	State.Generation = Generation;
	State.Config     = ServerConfig; // refresh old side; see FConnectionState::Config

	UE::ToolsetRegistry::FMCPClientToolset::Create(MCPConfig)
		.Next([WeakThis, ServerConfig, Generation](TValueOrError<TSharedPtr<UE::ToolsetRegistry::FMCPClientToolset>, FString> Result)
		{
			UMCPClientToolsetSubsystem* StrongThis = WeakThis.Get();
			if (!StrongThis)
			{
				return;
			}

			FConnectionState* ConnState = StrongThis->Connections.Find(ServerConfig.Name);
			if (!ConnState || ConnState->Generation != Generation)
			{
				return;
			}

			// Removes the entry entirely (terminal-failure path).
			auto RemoveEntry = [StrongThis, &ServerConfig, ConnState]
			{
				if (ConnState->RetryTicker.IsValid())
				{
					FTSTicker::GetCoreTicker().RemoveTicker(ConnState->RetryTicker);
				}
				StrongThis->Connections.Remove(ServerConfig.Name);
			};

			if (Result.HasError())
			{
				if (ServerConfig.RetryIntervalSeconds > 0.0f)
				{
					// Count this failure before scheduling so the backoff grows across attempts;
					// ScheduleRetry derives and logs the actual delay from the updated count.
					++ConnState->ConsecutiveFailures;
					UE_LOGF(LogMCPClientToolset, Verbose,
						"MCPClientToolset: '%ls' not ready (%ls)",
						*ServerConfig.Name, *Result.GetError());
					StrongThis->ScheduleRetry(ServerConfig);
				}
				else
				{
					UE_LOGF(LogMCPClientToolset, Warning,
						"MCPClientToolset: failed to connect '%ls' %ls",
						*ServerConfig.Name, *Result.GetError());
					RemoveEntry();
				}
				return;
			}

			TSharedPtr<UE::ToolsetRegistry::FMCPClientToolset> Toolset = Result.GetValue();

			auto RegistryResult = UToolsetRegistrySubsystem::Get();
			if (RegistryResult.HasError())
			{
				UE_LOGF(LogMCPClientToolset, Warning,
					"MCPClientToolset: could not register '%ls' %ls",
					*Toolset->GetToolsetName(), *RegistryResult.GetError());
				RemoveEntry();
				return;
			}

			StrongThis->Toolsets.Add(Toolset);
			RegistryResult.GetValue()->ToolsetRegistry.RegisterToolset(Toolset);

			// Connected, so stop the reconnect ticker a prior failed attempt may have scheduled and
			// clear the backoff. The entry stays in the map (its Config is the refresh old side), so
			// only the ticker and failure count are torn down here.
			if (ConnState->RetryTicker.IsValid())
			{
				FTSTicker::GetCoreTicker().RemoveTicker(ConnState->RetryTicker);
				ConnState->RetryTicker.Reset();
			}
			ConnState->ConsecutiveFailures = 0;

			UE_LOGF(LogMCPClientToolset, Log,
				"MCPClientToolset: registered '%ls'", *Toolset->GetToolsetName());
		});
}

float UMCPClientToolsetSubsystem::NextRetryDelay(float BaseInterval, int32 ConsecutiveFailures)
{
	const float Base = FMath::Max(MinRetryDelaySeconds, BaseInterval);
	// First retry (1 failure) uses the configured interval; each further consecutive failure doubles it.
	// Clamp the shift so 2^N can't overflow - 20 doublings already dwarf the backoff ceiling.
	const int32 Shift  = FMath::Clamp(ConsecutiveFailures - 1, 0, 20);
	const float Scaled = Base * static_cast<float>(1u << Shift);
	return FMath::Clamp(Scaled, Base, MaxRetryBackoffSeconds);
}

void UMCPClientToolsetSubsystem::ScheduleRetry(const FMCPServerConfig& ServerConfig)
{
	FConnectionState& State = Connections.FindOrAdd(ServerConfig.Name);
	if (State.RetryTicker.IsValid())
	{
		return;
	}

	const float Delay = NextRetryDelay(ServerConfig.RetryIntervalSeconds, State.ConsecutiveFailures);
	UE_LOGF(LogMCPClientToolset, Verbose,
		"MCPClientToolset: '%ls' retry #%d in %.1fs",
		*ServerConfig.Name, State.ConsecutiveFailures, Delay);

	TWeakObjectPtr<UMCPClientToolsetSubsystem> WeakThis(this);

	State.RetryTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([WeakThis, ServerConfig](float) -> bool
		{
			if (UMCPClientToolsetSubsystem* StrongThis = WeakThis.Get())
			{
				// One-shot: clear our own handle first so the next failure can re-arm with a longer
				// backoff (a still-valid handle would make ScheduleRetry early-out). TryConnectToolset
				// resolves asynchronously and re-schedules on its own failure.
				if (FConnectionState* S = StrongThis->Connections.Find(ServerConfig.Name))
				{
					S->RetryTicker.Reset();
				}
				StrongThis->TryConnectToolset(ServerConfig);
			}
			return false; // do not recur; the backoff re-arms explicitly on the next failure
		}), Delay);
}

void UMCPClientToolsetSubsystem::RegisterMCPServer(const FMCPServerConfig& Config)
{
	if (Config.Name.IsEmpty() || !Config.HasEndpoint())
	{
		UE_LOGF(LogMCPClientToolset, Warning,
			"MCPClientToolset: RegisterMCPServer ignored - Name empty, or no endpoint (ServerUrl for HTTP / ExePath for stdio)");
		return;
	}

	for (const TSharedPtr<UE::ToolsetRegistry::FMCPClientToolset>& Existing : Toolsets)
	{
		if (Existing.IsValid() && Existing->GetToolsetName() == Config.Name)
		{
			UE_LOGF(LogMCPClientToolset, Error,
				"MCPClientToolset: RegisterMCPServer('%ls') refused a connection with that name is already registered",
				*Config.Name);
			return;
		}
	}

	if (Config.bEnabled)
	{
		TryConnectToolset(Config);
	}
}

void UMCPClientToolsetSubsystem::UnregisterMCPServer(const FString& Name)
{
	auto RegistryResult = UToolsetRegistrySubsystem::Get();
	Toolsets.RemoveAll([&](const TSharedPtr<UE::ToolsetRegistry::FMCPClientToolset>& Toolset)
	{
		if (Toolset.IsValid() && Toolset->GetToolsetName() == Name)
		{
			if (RegistryResult.HasValue())
			{
				RegistryResult.GetValue()->ToolsetRegistry.UnregisterToolset(Toolset);
			}
			return true;
		}
		return false;
	});

	if (FConnectionState* State = Connections.Find(Name))
	{
		++NextGeneration;
		if (State->RetryTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(State->RetryTicker);
		}
		Connections.Remove(Name);
	}
}

void UMCPClientToolsetSubsystem::RefreshFromSettings()
{
	const UMCPToolsetSettings* Settings = GetDefault<UMCPToolsetSettings>();
	if (!Settings)
	{
		return;
	}

	// Project the tracked configs into the map shape ComputeRefreshActions expects.
	TMap<FString, FMCPServerConfig> OldConfigs;
	for (const TPair<FString, FConnectionState>& Pair : Connections)
	{
		OldConfigs.Add(Pair.Key, Pair.Value.Config);
	}

	FRefreshActions Actions = ComputeRefreshActions(Settings->MCPServers, OldConfigs);

	for (const FString& Name : Actions.ToUnregister)
	{
		UnregisterMCPServer(Name);
	}

	for (const FMCPServerConfig& Cfg : Actions.ToRegister)
	{
		TryConnectToolset(Cfg);
	}
}

UMCPClientToolsetSubsystem::FRefreshActions UMCPClientToolsetSubsystem::ComputeRefreshActions(
	const TArray<FMCPServerConfig>& DesiredSettings,
	const TMap<FString, FMCPServerConfig>& LiveConfigs)
{
	FRefreshActions Actions;

	// Names in DesiredSettings keyed for O(1) lookup.
	TMap<FString, const FMCPServerConfig*> DesiredByName;
	for (const FMCPServerConfig& Cfg : DesiredSettings)
	{
		if (!Cfg.Name.IsEmpty())
		{
			DesiredByName.Add(Cfg.Name, &Cfg);
		}
	}

	// Live/pending names: unregister if absent or disabled in new settings, or if any
	// connection-relevant field changed (the subsystem then re-registers with new values).
	for (const TPair<FString, FMCPServerConfig>& Pair : LiveConfigs)
	{
		const FString& Name = Pair.Key;
		const FMCPServerConfig& OldCfg = Pair.Value;

		const FMCPServerConfig* const* DesiredPtr = DesiredByName.Find(Name);
		if (!DesiredPtr || !(*DesiredPtr)->bEnabled)
		{
			Actions.ToUnregister.Add(Name);
			continue;
		}

		const FMCPServerConfig& NewCfg = **DesiredPtr;

		// Description is baked into the registered toolset (the registry adapter caches it), so a
		// description-only edit needs a re-register to reach the AI. We have no live-update path,
		// so treat it as a connection change and reconnect; description edits are rare.
		const bool bConnectionChanged =
			NewCfg.ServerUrl         != OldCfg.ServerUrl         ||
			NewCfg.Transport         != OldCfg.Transport         ||
			NewCfg.Auth              != OldCfg.Auth              ||
			NewCfg.OAuthClientId     != OldCfg.OAuthClientId     ||
			NewCfg.OAuthScope        != OldCfg.OAuthScope        ||
			NewCfg.OAuthCallbackPort != OldCfg.OAuthCallbackPort ||
			NewCfg.ApiKey            != OldCfg.ApiKey            ||
			NewCfg.ExePath           != OldCfg.ExePath           ||
			NewCfg.Args              != OldCfg.Args              ||
			NewCfg.Description       != OldCfg.Description;

		if (bConnectionChanged)
		{
			Actions.ToUnregister.Add(Name);
			Actions.ToRegister.Add(NewCfg);
		}
	}

	// Desired entries not yet tracked: register if enabled and able to connect. Connections are
	// name-keyed, so collapse duplicate names to a single Register (first occurrence wins); emitting
	// one per entry would clobber the first in-flight State in TryConnectToolset.
	TSet<FString> AlreadyRegistering;
	for (const FMCPServerConfig& Cfg : DesiredSettings)
	{
		if (Cfg.Name.IsEmpty() || !Cfg.HasEndpoint() || !Cfg.bEnabled)
		{
			continue;
		}

		if (!LiveConfigs.Contains(Cfg.Name) && !AlreadyRegistering.Contains(Cfg.Name))
		{
			Actions.ToRegister.Add(Cfg);
			AlreadyRegistering.Add(Cfg.Name);
		}
	}

	return Actions;
}

void UMCPClientToolsetSubsystem::Deinitialize()
{
	for (TPair<FString, FConnectionState>& Pair : Connections)
	{
		if (Pair.Value.RetryTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Pair.Value.RetryTicker);
		}
	}
	Connections.Empty();

	auto RegistryResult = UToolsetRegistrySubsystem::Get();
	if (RegistryResult.HasValue())
	{
		for (TSharedPtr<UE::ToolsetRegistry::FMCPClientToolset>& Toolset : Toolsets)
		{
			if (Toolset.IsValid())
			{
				RegistryResult.GetValue()->ToolsetRegistry.UnregisterToolset(Toolset);
			}
		}
	}
	Toolsets.Empty();

	Super::Deinitialize();
}
