// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Templates/SharedPointer.h"

#include "MCPClientToolsetSubsystem.generated.h"

namespace UE::ToolsetRegistry
{
	class FMCPClientToolset;
}

struct FMCPServerConfig;

/** Editor subsystem that reads UMCPToolsetSettings on startup, creates FMCPClientToolset
 *  instances, and registers them with UToolsetRegistrySubsystem. */
UCLASS(MinimalAPI)
class UMCPClientToolsetSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Register an MCP server connection at runtime. Plugins use this to
	 *  register dynamically-discovered MCP servers
	 *
	 *  Names must be unique. If a connection with the same Name is already
	 *  registered (whether from settings or a prior call), this logs an
	 *  error and returns without doing anything. To replace an existing
	 *  connection, call UnregisterMCPServer first. */
	MCPCLIENTTOOLSET_API void RegisterMCPServer(const FMCPServerConfig& Config);

	/** Drop a registered MCP server connection by Name. Cleanly unregisters
	 *  it from the toolset registry (which broadcasts the change so any
	 *  downstream consumers drop the tools) and removes it from this
	 *  subsystem's tracked list. No-op when no connection with that Name
	 *  is registered */
	MCPCLIENTTOOLSET_API void UnregisterMCPServer(const FString& Name);

private:
	/** Build an FMCPClientToolset::FConfig from ServerConfig and kick off Create().
	 *  On failure, schedules a retry via ScheduleRetry() if RetryIntervalSeconds > 0. */
	void TryConnectToolset(const FMCPServerConfig& ServerConfig);

	/** Schedule a one-shot ticker that calls TryConnectToolset() after the configured
	 *  retry interval. Cancelled if the subsystem is deinitialized first. */
	void ScheduleRetry(const FMCPServerConfig& ServerConfig);

	struct FConnectionState
	{
		FTSTicker::FDelegateHandle RetryTicker;
		uint64 Generation = 0;
	};

	TArray<TSharedPtr<UE::ToolsetRegistry::FMCPClientToolset>> Toolsets;
	TMap<FString, FConnectionState> PendingConnections;
	uint64 NextGeneration = 0;
};
