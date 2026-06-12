// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Ticker.h"
#include "EditorSubsystem.h"
#include "Templates/SharedPointer.h"
#include "MCPClientToolset/MCPToolsetSettings.h"

#include "MCPClientToolsetSubsystem.generated.h"

namespace UE::ToolsetRegistry
{
	class FMCPClientToolset;
}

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

	/** React to a change in UMCPToolsetSettings::MCPServers: register new/changed servers and
	 *  unregister removed/disabled ones without an editor restart. Safe to call after any
	 *  programmatic edit to the settings array. */
	MCPCLIENTTOOLSET_API void RefreshFromSettings();

private:
	/** Build an FMCPClientToolset::FConfig from ServerConfig and kick off Create().
	 *  On failure, schedules a retry via ScheduleRetry() if RetryIntervalSeconds > 0. */
	void TryConnectToolset(const FMCPServerConfig& ServerConfig);

	/** Schedule a one-shot ticker that calls TryConnectToolset() after the configured
	 *  retry interval. Cancelled if the subsystem is deinitialized first. */
	void ScheduleRetry(const FMCPServerConfig& ServerConfig);

	/** The minimal set of unregister-then-register actions RefreshFromSettings should drive. */
	struct FRefreshActions
	{
		TArray<FString>          ToUnregister; // names to unregister (config changed, or disabled/absent)
		TArray<FMCPServerConfig> ToRegister;   // configs to register (new or changed)
	};

	/**
	 * Pure diff: compare desired settings against LiveConfigs (the configs the subsystem last
	 * attempted/registered, one entry per name) and return the minimal set of unregister-then-register
	 * actions needed to make the live set match DesiredSettings.
	 */
	static FRefreshActions ComputeRefreshActions(
		const TArray<FMCPServerConfig>& DesiredSettings,
		const TMap<FString, FMCPServerConfig>& LiveConfigs);

	struct FConnectionState
	{
		FTSTicker::FDelegateHandle RetryTicker;
		uint64 Generation = 0;
		/** Config this entry was last attempted/registered with. The authoritative old side for
		 *  refresh diffs; never re-read from settings, so a URL change stays visible. */
		FMCPServerConfig Config;
	};

	TArray<TSharedPtr<UE::ToolsetRegistry::FMCPClientToolset>> Toolsets;
	/** Tracks both pending and live connections; entries survive past connection success so their
	 *  Config stays available as the refresh old side. */
	TMap<FString, FConnectionState> Connections;
	uint64 NextGeneration = 0;

	// The spec reaches ComputeRefreshActions directly to unit-test the pure diff.
	friend class FMCPClientToolsetSubsystemSpec;
};
