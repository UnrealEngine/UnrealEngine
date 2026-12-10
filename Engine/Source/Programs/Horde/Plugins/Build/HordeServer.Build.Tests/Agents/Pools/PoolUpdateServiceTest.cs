// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Pools;
using HordeServer.Agents;
using HordeServer.Agents.Pools;
using HordeServer.Projects;
using HordeServer.Streams;
using HordeServer.VersionControl.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Agents.Pools;

[TestClass]
public class PoolUpdateServiceTest : BuildTestSetup
{
	private PoolUpdateService _pus = default!;
	private IPool _pool = default!;
	private IAgent _enabledAgent = default!;
	private IAgent _disabledAgent = default!;
	private IAgent _disabledAgentBeyondGracePeriod = default!;

	[TestInitialize]
	public async Task SetupAsync()
	{
		await UpdateConfigAsync(x => x.Plugins.GetComputeConfig().Pools.Clear());
		_pus = new PoolUpdateService(AgentService, PoolService, PoolCollection, Clock, ServiceProvider.GetRequiredService<IOptionsMonitor<BuildConfig>>(), ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeConfig>>(), Tracer, new NullLogger<PoolUpdateService>());
		_pool = await CreatePoolAsync(new PoolConfig { Name = "testPool", EnableAutoscaling = true });
		_enabledAgent = await CreateAgentAsync(_pool, true);
		_disabledAgent = await CreateAgentAsync(_pool, false, status: AgentStatus.Stopped);
		_disabledAgentBeyondGracePeriod = await CreateAgentAsync(_pool, enabled: false, adjustClockBy: -TimeSpan.FromHours(9), status: AgentStatus.Stopped);
	}

	private async Task RefreshAgentsAsync()
	{
		_enabledAgent = (await AgentService.GetAgentAsync(_enabledAgent.Id))!;
		_disabledAgent = (await AgentService.GetAgentAsync(_disabledAgent.Id))!;
		_disabledAgentBeyondGracePeriod = (await AgentService.GetAgentAsync(_disabledAgentBeyondGracePeriod.Id))!;
	}

	public override async ValueTask DisposeAsync()
	{
		GC.SuppressFinalize(this);
		await base.DisposeAsync();

		await _pus.DisposeAsync();
	}

	[TestMethod]
	public async Task ShutdownDisabledAgents_WithDefaultGlobalGracePeriod_DoesNotRequestShutdownAsync()
	{
		// Act
		await _pus.ShutdownDisabledAgentsAsync(CancellationToken.None);
		await RefreshAgentsAsync();

		// Assert
		Assert.IsFalse(_enabledAgent.RequestShutdown);
		Assert.IsFalse(_disabledAgent.RequestShutdown);
		Assert.IsFalse(_disabledAgentBeyondGracePeriod.RequestShutdown);
	}

	[TestMethod]
	public async Task ShutdownDisabledAgents_WithGlobalGracePeriod_RequestsShutdownAsync()
	{
		// Arrange
		await UpdateConfigAsync(config => config.Plugins.GetBuildConfig().AgentShutdownIfDisabledGracePeriod = TimeSpan.FromHours(3.0));

		// Act
		await _pus.ShutdownDisabledAgentsAsync(CancellationToken.None);
		await RefreshAgentsAsync();

		// Assert
		Assert.IsFalse(_enabledAgent.RequestShutdown);
		Assert.IsFalse(_disabledAgent.RequestShutdown);
		Assert.IsTrue(_disabledAgentBeyondGracePeriod.RequestShutdown);
	}

	[TestMethod]
	public async Task ShutdownDisabledAgents_WithPerPoolGracePeriod_DoesNotRequestShutdownAsync()
	{
		// Arrange
		// Explicitly set the grace period for the pool to be longer than the default of 8 hours
		await UpdateConfigAsync(config => config.Plugins.GetComputeConfig().Pools[0].ShutdownIfDisabledGracePeriod = TimeSpan.FromHours(24.0));

		// Act
		await _pus.ShutdownDisabledAgentsAsync(CancellationToken.None);
		await RefreshAgentsAsync();

		// Assert
		Assert.IsFalse(_enabledAgent.RequestShutdown);
		Assert.IsFalse(_disabledAgent.RequestShutdown);
		Assert.IsFalse(_disabledAgentBeyondGracePeriod.RequestShutdown);
	}

	[TestMethod]
	public async Task ShutdownDisabledAgents_WithAutoScalingOff_DoesNotRequestShutdownAsync()
	{
		// Arrange
		await UpdateConfigAsync(config => config.Plugins.GetComputeConfig().Pools[0].EnableAutoscaling = false);

		// Act
		await _pus.ShutdownDisabledAgentsAsync(CancellationToken.None);
		await RefreshAgentsAsync();

		// Assert
		Assert.IsFalse(_enabledAgent.RequestShutdown);
		Assert.IsFalse(_disabledAgent.RequestShutdown);
		Assert.IsFalse(_disabledAgentBeyondGracePeriod.RequestShutdown);
	}

	[TestMethod]
	[DataRow(false, 50)]
	[DataRow(false, null)]
	[DataRow(false, 0)]
	[DataRow(false, 50, null, 0, 2)]
	[DataRow(true, 200)]
	[DataRow(true, 200, 50)]
	[DataRow(true, 200, null)]
	[DataRow(true, null, 0, 50, 300)]
	public async Task AutoConformAgentsAsync(bool conformRequested, params int?[] autoConformThresholdsMb)
	{
		// Arrange
		IAgent agent = await CreateAutoConformAgentAsync(100, autoConformThresholdsMb);

		// Act
		await _pus.UpdatePoolsAsync(CancellationToken.None);
		await _pus.AutoConformAgentsAsync(CancellationToken.None);
		agent = (await AgentService.GetAgentAsync(agent.Id))!;

		// Assert
		Assert.AreEqual(conformRequested, agent.RequestFullConform);
	}

	private async Task<IAgent> CreateAutoConformAgentAsync(int freeDiskSpaceMb, params int?[] autoConformThresholdsMb)
	{
		Dictionary<string, AgentConfig> agentTypes = new();
		Dictionary<string, WorkspaceConfig> workspaceTypes = new();
		for (int i = 0; i < autoConformThresholdsMb.Length; i++)
		{
			string workspaceId = "myWorkspace" + i;
			string agentTypeName = "myAgentType" + i;
			agentTypes[agentTypeName] = new AgentConfig { Pool = _pool.Id, Workspace = workspaceId };
			workspaceTypes[workspaceId] = new WorkspaceConfig { Identifier = workspaceId, ConformDiskFreeSpace = autoConformThresholdsMb[i] };
		}

		await UpdateConfigAsync(x =>
		{
			x.Plugins.GetBuildConfig().Projects.Clear();
			x.Plugins.GetBuildConfig().Projects.Add(new ProjectConfig { Streams = [new StreamConfig { WorkspaceTypes = workspaceTypes, AgentTypes = agentTypes }]});
		});

		IAgent? agent = await CreateAgentAsync(_pool, properties: [$"{KnownPropertyNames.WorkingDiskFreeSpace}={freeDiskSpaceMb * 1024 * 1024}"]);
		agent = await agent.TryTerminateSessionAsync(); // Make agent status = stopped
		Assert.IsNotNull(agent);
		return agent;
	}

	private const string AutoSdkStream = "//Test/AutoSdk";

	/// <summary>
	/// Configures a single stream whose agent types all point at the test pool, with the given useAutoSdk value, plus a
	/// Perforce cluster offering an AutoSDK stream. Returns an agent in the pool.
	/// </summary>
	private async Task<IAgent> CreateAutoSdkScenarioAsync(bool? useAutoSdk, ConfigVersion version, List<string>? autoSdkView = null)
	{
		PoolId poolId = _pool.Id;

		// Under V0/V1 the pool has to live in the database rather than config: GetConfigsAsync returns both sources
		// with no dedup, and PoolService.GetPoolLookupAsync would then throw on the duplicate id. Removing the config
		// pool without replacing it would leave the agent in a pool that no longer resolves, so the assertions below
		// would pass against an empty workspace set.
		if (version < ConfigVersion.PoolsInConfigFiles)
		{
			await UpdateConfigAsync(config =>
			{
				config.Version = (int)version;
				config.Plugins.GetComputeConfig().Pools.Clear();
			});
			IPool dbPool = await CreatePoolViaDatabaseAsync(new PoolConfig { Id = poolId, Name = poolId.ToString(), EnableAutoscaling = true });
			Assert.AreEqual(poolId, dbPool.Id);
		}

		await UpdateConfigAsync(config =>
		{
			config.Version = (int)version;

			BuildConfig buildConfig = config.Plugins.GetBuildConfig();
			buildConfig.PerforceClusters.Clear();
			buildConfig.PerforceClusters.Add(new PerforceCluster
			{
				Name = PerforceCluster.DefaultName,
				// No Properties, so this matches any agent
				AutoSdk = [new AutoSdkWorkspace { Name = "AutoSDK", Stream = AutoSdkStream }]
			});

			buildConfig.Projects.Clear();
			buildConfig.Projects.Add(new ProjectConfig
			{
				Streams =
				[
					new StreamConfig
					{
						WorkspaceTypes = new Dictionary<string, WorkspaceConfig>
						{
							["ws1"] = new WorkspaceConfig { Identifier = "ws1", UseAutoSdk = useAutoSdk, AutoSdkView = autoSdkView }
						},
						AgentTypes = new Dictionary<string, AgentConfig>
						{
							["at1"] = new AgentConfig { Pool = _pool.Id, Workspace = "ws1" }
						}
					}
				]
			});
		});

		if (version < ConfigVersion.PoolsInConfigFiles)
		{
			await _pus.UpdatePoolsAsync(CancellationToken.None);
		}

		return await CreateAgentAsync(_pool);
	}

	private async Task<HashSet<AgentWorkspaceInfo>> GetConformWorkspacesAsync(IAgent agent)
	{
		BuildConfig buildConfig = ServiceProvider.GetRequiredService<IOptionsMonitor<BuildConfig>>().CurrentValue;
		HashSet<AgentWorkspaceInfo> workspaces = await PoolService.GetWorkspacesAsync(agent, Clock.UtcNow, buildConfig, CancellationToken.None);

		// The stream's workspace type must always resolve, otherwise assertions that no AutoSDK workspace was attached
		// would pass against an empty set.
		Assert.IsTrue(workspaces.Any(x => x.Identifier == "ws1"));
		return workspaces;
	}

	/// <summary>
	/// A pool whose contributing workspace types all disable AutoSDK must not get an AutoSDK workspace in its conform
	/// set. Regression test: the no-contributor case resolves to AutoSdkConfig.None, which is non-null with an empty
	/// view, and the conform gate used to test only for null. That attached an unfiltered AutoSDK workspace, which
	/// ManagedWorkspace interprets as a request to sync the entire depot.
	/// </summary>
	[TestMethod]
	public async Task GetWorkspaces_WithAutoSdkDisabled_DoesNotAttachAutoSdkAsync()
	{
		IAgent agent = await CreateAutoSdkScenarioAsync(useAutoSdk: false, ConfigVersion.PoolsInConfigFiles);

		HashSet<AgentWorkspaceInfo> workspaces = await GetConformWorkspacesAsync(agent);

		// Filter on Stream: AgentWorkspaceInfo.GetHashCode deliberately ignores View, so set membership is not a safe
		// way to assert on this.
		Assert.IsFalse(workspaces.Any(x => x.Stream == AutoSdkStream));
	}

	/// <summary>
	/// The config-file and legacy database pool paths must agree on whether AutoSDK is attached. Before the fix these
	/// diverged: the database round-trip unset the empty AutoSdkConfig field so it read back as null, while the
	/// config-file path kept the non-null AutoSdkConfig.None sentinel in memory. Migrating pools into config files is
	/// what made the latent bug visible.
	/// </summary>
	[TestMethod]
	[DataRow(ConfigVersion.Initial)]
	[DataRow(ConfigVersion.PoolsInConfigFiles)]
	public async Task GetWorkspaces_WithAutoSdkDisabled_IsConsistentAcrossConfigVersionsAsync(ConfigVersion version)
	{
		IAgent agent = await CreateAutoSdkScenarioAsync(useAutoSdk: false, version);

		HashSet<AgentWorkspaceInfo> workspaces = await GetConformWorkspacesAsync(agent);

		Assert.IsFalse(workspaces.Any(x => x.Stream == AutoSdkStream));
	}

	/// <summary>
	/// Guards against over-correcting into "AutoSDK never attaches": a workspace type that enables AutoSDK must still
	/// get the workspace, with its view preserved.
	/// </summary>
	[TestMethod]
	public async Task GetWorkspaces_WithAutoSdkEnabled_AttachesAutoSdkWithViewAsync()
	{
		IAgent agent = await CreateAutoSdkScenarioAsync(useAutoSdk: true, ConfigVersion.PoolsInConfigFiles, autoSdkView: ["Platform/Sdk/..."]);

		HashSet<AgentWorkspaceInfo> workspaces = await GetConformWorkspacesAsync(agent);

		AgentWorkspaceInfo? autoSdk = workspaces.FirstOrDefault(x => x.Stream == AutoSdkStream);
		Assert.IsNotNull(autoSdk);
		CollectionAssert.AreEqual(new List<string> { "Platform/Sdk/..." }, autoSdk.View?.ToList());
	}

	/// <summary>
	/// An unset useAutoSdk defaults to enabled, and with no view configured it falls back to syncing the whole depot.
	/// </summary>
	[TestMethod]
	public async Task GetWorkspaces_WithAutoSdkUnset_AttachesFullAutoSdkAsync()
	{
		IAgent agent = await CreateAutoSdkScenarioAsync(useAutoSdk: null, ConfigVersion.PoolsInConfigFiles);

		HashSet<AgentWorkspaceInfo> workspaces = await GetConformWorkspacesAsync(agent);

		AgentWorkspaceInfo? autoSdk = workspaces.FirstOrDefault(x => x.Stream == AutoSdkStream);
		Assert.IsNotNull(autoSdk);
		CollectionAssert.AreEqual(new List<string> { "..." }, autoSdk.View?.ToList());
	}

	[TestMethod]
	public async Task UpdatePools_V1_UpdatesAllPoolsRegardlessAsync()
	{
		await UpdateConfigAsync(config =>
		{
			config.Version = (int)ConfigVersion.Initial;
			config.Plugins.GetBuildConfig().Projects.Clear();
			config.Plugins.GetBuildConfig().Projects.Add(new ProjectConfig
			{
				Streams =
				[
					new StreamConfig
					{
						WorkspaceTypes = new Dictionary<string, WorkspaceConfig>
						{
							["ws3"] = new WorkspaceConfig { Identifier = "ws3" }
						},
						AgentTypes = new Dictionary<string, AgentConfig>
						{
							["at3"] = new AgentConfig { Pool = _pool.Id, Workspace = "ws3" }
						}
					}
				]
			});
		});

		await _pus.UpdatePoolsAsync(CancellationToken.None);

		IPool? pool = await PoolCollection.GetAsync(_pool.Id);
		Assert.IsNotNull(pool);
		Assert.AreEqual(1, pool.Workspaces.Count);
	}
}
