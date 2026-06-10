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
		if (!ServerConfig.bEnabled || ServerConfig.Name.IsEmpty() || ServerConfig.ServerUrl.IsEmpty())
		{
			continue;
		}

		TryConnectToolset(ServerConfig);
	}
}

void UMCPClientToolsetSubsystem::TryConnectToolset(const FMCPServerConfig& ServerConfig)
{
	UE::ToolsetRegistry::FMCPClientToolset::FConfig MCPConfig;
	MCPConfig.Name            = ServerConfig.Name;
	MCPConfig.Description     = ServerConfig.Description;
	MCPConfig.ServerUrl       = ServerConfig.ServerUrl;
	MCPConfig.ApiKey          = ServerConfig.ApiKey;
	MCPConfig.bStreamableHTTP = (ServerConfig.Transport == EMCPTransport::StreamableHTTP);
	MCPConfig.bOAuth          = (ServerConfig.Auth      == EMCPAuth::OAuth2);
	MCPConfig.OAuthClientId   = ServerConfig.OAuthClientId;
	MCPConfig.OAuthScope      = ServerConfig.OAuthScope;

	TWeakObjectPtr<UMCPClientToolsetSubsystem> WeakThis(this);
	const uint64 Generation = NextGeneration;
	PendingConnections.FindOrAdd(ServerConfig.Name).Generation = Generation;

	UE::ToolsetRegistry::FMCPClientToolset::Create(MCPConfig)
		.Next([WeakThis, ServerConfig, Generation](TValueOrError<TSharedPtr<UE::ToolsetRegistry::FMCPClientToolset>, FString> Result)
		{
			UMCPClientToolsetSubsystem* StrongThis = WeakThis.Get();
			if (!StrongThis)
			{
				return;
			}

			FConnectionState* State = StrongThis->PendingConnections.Find(ServerConfig.Name);
			if (!State || State->Generation != Generation)
			{
				return;
			}

			auto RemovePending = [StrongThis, &ServerConfig, State]
			{
				if (State->RetryTicker.IsValid())
				{
					FTSTicker::GetCoreTicker().RemoveTicker(State->RetryTicker);
				}
				StrongThis->PendingConnections.Remove(ServerConfig.Name);
			};

			if (Result.HasError())
			{
				if (ServerConfig.RetryIntervalSeconds > 0.0f)
				{
					UE_LOGF(LogMCPClientToolset, Verbose,
						"MCPClientToolset: '%ls' not ready (%ls); retrying in %.1fs",
						*ServerConfig.Name, *Result.GetError(), ServerConfig.RetryIntervalSeconds);
					StrongThis->ScheduleRetry(ServerConfig);
				}
				else
				{
					UE_LOGF(LogMCPClientToolset, Warning,
						"MCPClientToolset: failed to connect '%ls' %ls",
						*ServerConfig.Name, *Result.GetError());
					RemovePending();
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
				RemovePending();
				return;
			}

			StrongThis->Toolsets.Add(Toolset);
			RegistryResult.GetValue()->ToolsetRegistry.RegisterToolset(Toolset);
			RemovePending();

			UE_LOGF(LogMCPClientToolset, Log,
				"MCPClientToolset: registered '%ls'", *Toolset->GetToolsetName());
		});
}

void UMCPClientToolsetSubsystem::ScheduleRetry(const FMCPServerConfig& ServerConfig)
{
	FConnectionState& State = PendingConnections.FindOrAdd(ServerConfig.Name);
	if (State.RetryTicker.IsValid())
	{
		return;
	}

	TWeakObjectPtr<UMCPClientToolsetSubsystem> WeakThis(this);
	const float Interval = FMath::Max(0.5f, ServerConfig.RetryIntervalSeconds);

	State.RetryTicker = FTSTicker::GetCoreTicker().AddTicker(
		FTickerDelegate::CreateLambda([WeakThis, ServerConfig](float) -> bool
		{
			if (UMCPClientToolsetSubsystem* StrongThis = WeakThis.Get())
			{
				StrongThis->TryConnectToolset(ServerConfig);
			}
			// Recurring; the success path in TryConnectToolset removes us.
			return true;
		}), Interval);
}

void UMCPClientToolsetSubsystem::RegisterMCPServer(const FMCPServerConfig& Config)
{
	if (Config.Name.IsEmpty() || Config.ServerUrl.IsEmpty())
	{
		UE_LOGF(LogMCPClientToolset, Warning,
			"MCPClientToolset: RegisterMCPServer ignored - Name or ServerUrl empty");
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

	if (FConnectionState* State = PendingConnections.Find(Name))
	{
		++NextGeneration;
		if (State->RetryTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(State->RetryTicker);
		}
		PendingConnections.Remove(Name);
	}
}

void UMCPClientToolsetSubsystem::Deinitialize()
{
	for (TPair<FString, FConnectionState>& Pair : PendingConnections)
	{
		if (Pair.Value.RetryTicker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(Pair.Value.RetryTicker);
		}
	}
	PendingConnections.Empty();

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
