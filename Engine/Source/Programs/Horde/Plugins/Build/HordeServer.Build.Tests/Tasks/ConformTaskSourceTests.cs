// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Jobs;
using HordeCommon.Rpc.Messages;
using HordeServer.Agents;
using HordeServer.Agents.Pools;
using HordeServer.Jobs;
using HordeServer.Projects;
using HordeServer.Streams;
using HordeServer.Tasks;
using HordeServer.VersionControl.Perforce;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Tasks;

/// <summary>
/// Stands in for the Lore plugin's LoreWorkspaceEnricher, which lives in a separate plugin assembly. Mirrors the
/// parts that matter here: it identifies a Lore workspace by "name=Lore" in Method, and the only field it rewrites
/// is ServerAndPort.
/// </summary>
internal sealed class LoreEnricherStub : IWorkspaceMessageEnricher
{
	public const string LoreServerAddress = "https://lore.example.com:443";

	/// <summary>Identifiers passed to EnrichConformWorkspaceAsync, in call order</summary>
	public List<string> ConformCalls { get; } = [];

	/// <inheritdoc/>
	public Task EnrichAsync(RpcAgentWorkspace workspace, AgentWorkspaceInfo workspaceInfo, IAgent agent, IJob job, bool forAutoSdk, CancellationToken cancellationToken)
		=> Task.CompletedTask;

	/// <inheritdoc/>
	public string? GetConformDriverName(RpcAgentWorkspace workspace)
		=> IsLore(workspace) ? "LoreDriver" : null;

	static bool IsLore(RpcAgentWorkspace workspace)
		=> !String.IsNullOrEmpty(workspace.Method) && workspace.Method.Contains("name=Lore", StringComparison.OrdinalIgnoreCase);

	/// <inheritdoc/>
	public Task EnrichConformWorkspaceAsync(RpcAgentWorkspace workspace, IAgent agent, CancellationToken cancellationToken)
	{
		ConformCalls.Add(workspace.Identifier);
		if (!String.IsNullOrEmpty(workspace.Method) && workspace.Method.Contains("name=Lore", StringComparison.OrdinalIgnoreCase))
		{
			workspace.ServerAndPort = LoreServerAddress;
		}
		return Task.CompletedTask;
	}
}

[TestClass]
public class ConformTaskSourceTests : BuildTestSetup
{
	private const string ClusterServer = "ssl:perforce-test:1666";
	private const string AutoSdkStream = "//Test/AutoSdk";
	private const string AutoSdkIdentifier = "AutoSDK-Win";
	private const string LoreIdentifier = "Lore-Full";
	private const string LoreMethod = "name=Lore&branch=main";

	private readonly LoreEnricherStub _enricher = new();

	private IPool _pool = default!;

	[TestInitialize]
	public async Task SetupAsync()
	{
		_pool = await CreatePoolAsync(new PoolConfig { Name = "loreConformPool" });

		await UpdateConfigAsync(config =>
		{
			BuildConfig buildConfig = config.Plugins.GetBuildConfig();

			buildConfig.PerforceClusters.Clear();
			buildConfig.PerforceClusters.Add(new PerforceCluster
			{
				Name = PerforceCluster.DefaultName,
				// No Properties or Condition on either entry, so both match any agent
				Servers = [new PerforceServer { ServerAndPort = ClusterServer }],
				AutoSdk = [new AutoSdkWorkspace { Name = AutoSdkIdentifier, Stream = AutoSdkStream }]
			});

			buildConfig.Projects.Clear();
			buildConfig.Projects.Add(new ProjectConfig
			{
				Streams =
				[
					new StreamConfig
					{
						// Cluster is left to StreamConfig.ClusterName, which defaults to PerforceCluster.DefaultName.
						// The AutoSDK workspace's cluster is derived from the same value, which is why the two share a
						// cluster and there is no config-only way to keep them apart.
						WorkspaceTypes = new Dictionary<string, WorkspaceConfig>
						{
							[LoreIdentifier] = new WorkspaceConfig { Identifier = LoreIdentifier, Stream = "Test-Lore", Method = LoreMethod, UseAutoSdk = true }
						},
						AgentTypes = new Dictionary<string, AgentConfig>
						{
							["at1"] = new AgentConfig { Pool = _pool.Id, Workspace = LoreIdentifier }
						}
					}
				]
			});
		});

		// Otherwise SelectServerAsync finds no candidate entry for the cluster and falls back to resolving the
		// server over the network.
		PerforceLoadBalancer loadBalancer = ServiceProvider.GetRequiredService<PerforceLoadBalancer>();
		loadBalancer._p4InfoProbeOverride = (serverAndPort, cancellationToken) => Task.FromResult(new PerforceLoadBalancer.ServerHealth(PerforceServerStatus.Healthy, "Stubbed probe"));
		await loadBalancer.UpdateHealthTestOnlyAsync(PerforceCluster.DefaultName, ClusterServer, null, CancellationToken.None);
	}

	private ConformTaskSource CreateTaskSourceWithEnricher()
	{
		// A List rather than an array: CreateInstance takes params object[], and an array of enrichers would bind as
		// the params array itself rather than as the single IEnumerable argument.
		List<IWorkspaceMessageEnricher> enrichers = [_enricher];
		return ActivatorUtilities.CreateInstance<ConformTaskSource>(ServiceProvider, enrichers);
	}

	/// <summary>
	/// A workspace enricher must not be able to redirect the Perforce-backed AutoSDK workspace at the VCS endpoint it
	/// rewrote a sibling workspace to. TryAddWorkspaceMessageAsync reuses the first same-cluster message's
	/// ServerAndPort to keep an agent on one server, so enriching each message as it was added let the Lore
	/// workspace's rewritten address become the "previously selected server" for every workspace added after it -
	/// including AutoSDK, whose conform then ran p4 login against the Lore address and failed to resolve it.
	/// </summary>
	[TestMethod]
	public async Task GetWorkspaces_WithLoreEnricher_DoesNotLeakLoreServerOntoAutoSdkAsync()
	{
		IAgent agent = await CreateAgentAsync(_pool);

		// The bug only reproduces when the enriched workspace is added first, which is the real order:
		// PoolService.GetWorkspacesAsync unions the pools' workspaces and appends AutoSDK last. Asserted rather
		// than assumed, so a change to that order fails here instead of quietly making the test vacuous.
		BuildConfig buildConfig = ServiceProvider.GetRequiredService<IOptionsMonitor<BuildConfig>>().CurrentValue;
		List<AgentWorkspaceInfo> conformWorkspaces = [.. await PoolService.GetWorkspacesAsync(agent, Clock.UtcNow, buildConfig, CancellationToken.None)];
		Assert.AreEqual(2, conformWorkspaces.Count);
		Assert.AreEqual(LoreIdentifier, conformWorkspaces[0].Identifier);
		Assert.AreEqual(AutoSdkIdentifier, conformWorkspaces[1].Identifier);

		await using ConformTaskSource conformTaskSource = CreateTaskSourceWithEnricher();

		List<RpcAgentWorkspace> workspaces = [];
		Assert.IsTrue(await conformTaskSource.GetWorkspacesAsync(agent, workspaces, CancellationToken.None));

		RpcAgentWorkspace autoSdkWorkspace = workspaces.First(x => x.Identifier == AutoSdkIdentifier);
		Assert.AreEqual(ClusterServer, autoSdkWorkspace.ServerAndPort);

		// The enricher must still have run over the Lore workspace; the fix reorders the work, it does not skip it.
		RpcAgentWorkspace loreWorkspace = workspaces.First(x => x.Identifier == LoreIdentifier);
		Assert.AreEqual(LoreEnricherStub.LoreServerAddress, loreWorkspace.ServerAndPort);
		CollectionAssert.AreEquivalent(new[] { LoreIdentifier, AutoSdkIdentifier }, _enricher.ConformCalls);
	}

	/// <summary>
	/// A conform deletes the workspaces the agent is leaving. One that only its own driver can release (a Lore SWFS
	/// instance) must be removed by that driver, so the conform driver is chosen from the agent's current workspaces
	/// as well as the pending ones.
	/// </summary>
	[TestMethod]
	public async Task GetConformDriverName_AgentLeavingLore_StillRunsTheLoreDriverAsync()
	{
		await using ConformTaskSource conformTaskSource = CreateTaskSourceWithEnricher();

		RpcAgentWorkspace perforceOnly = new() { Identifier = "P4-Only", Method = String.Empty };
		AgentWorkspaceInfo leavingLore = new(null, null, LoreIdentifier, "Test-Lore", null, false, LoreMethod);
		AgentWorkspaceInfo perforceHeld = new(null, null, "P4-Only", "//Test/Main", null, false, null);

		Assert.AreEqual("LoreDriver", conformTaskSource.GetConformDriverName([perforceOnly], [leavingLore, perforceHeld]), "Leaving Lore");
		Assert.AreEqual(String.Empty, conformTaskSource.GetConformDriverName([perforceOnly], [perforceHeld]), "No Lore anywhere");
		Assert.AreEqual("LoreDriver", conformTaskSource.GetConformDriverName([new RpcAgentWorkspace { Identifier = LoreIdentifier, Method = LoreMethod }], []), "Moving to Lore");
	}

	/// <summary>
	/// GetWorkspacesAsync appends to a caller-owned list, so it must only enrich the messages it added itself.
	/// </summary>
	[TestMethod]
	public async Task GetWorkspaces_WithExistingWorkspaces_DoesNotReEnrichThemAsync()
	{
		IAgent agent = await CreateAgentAsync(_pool);

		await using ConformTaskSource conformTaskSource = CreateTaskSourceWithEnricher();

		// A different cluster, so this entry does not take part in the same-cluster server reuse
		RpcAgentWorkspace existingWorkspace = new()
		{
			ConfiguredCluster = "OtherCluster",
			Cluster = "OtherCluster",
			Identifier = "AlreadyEnriched",
			Method = LoreMethod,
			ServerAndPort = "ssl:other-server:1666"
		};

		List<RpcAgentWorkspace> workspaces = [existingWorkspace];
		Assert.IsTrue(await conformTaskSource.GetWorkspacesAsync(agent, workspaces, CancellationToken.None));

		Assert.AreEqual("ssl:other-server:1666", existingWorkspace.ServerAndPort);
		CollectionAssert.DoesNotContain(_enricher.ConformCalls, "AlreadyEnriched");
	}
}
