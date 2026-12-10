// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Leases;
using EpicGames.Horde.Agents.Pools;
using EpicGames.Horde.Agents.Sessions;
using EpicGames.Horde.Tools;
using Google.Protobuf;
using Google.Protobuf.WellKnownTypes;
using HordeCommon.Rpc.Messages;
using HordeCommon.Rpc.Tasks;
using HordeServer.Agents;
using HordeServer.Server;
using HordeServer.Tasks;
using HordeServer.Utilities;
using Microsoft.Extensions.DependencyInjection;

namespace HordeServer.Tests.Agents;

[TestClass]
public class AgentSoftwareMetricsTests : ComputeTestSetup
{
	static readonly ToolId s_canaryToolId = new ToolId("horde-agent-canary");

	[TestInitialize]
	public async Task SetupAsync()
	{
		ComputeConfig computeConfig = new ComputeConfig();
		computeConfig.Software.Add(new AgentSoftwareConfig { ToolId = s_canaryToolId, Condition = "Canary == 'true'" });

		GlobalConfig globalConfig = new GlobalConfig();
		globalConfig.Plugins.AddComputeConfig(computeConfig);
		await SetConfigAsync(globalConfig);
	}

	[TestMethod]
	public async Task CountsAgentsBySoftwareToolVersionAndSessionAsync()
	{
		using MetricRecorder recorder = new MetricRecorder(Meter, "horde.agent.software");

		// An agent whose session has expired, as an agent that went offline during a rollout
		await CreateAgentAsync("agent8", "1.0");
		await Clock.AdvanceAsync(AgentService.SessionExpiryTime + TimeSpan.FromMinutes(1.0));

		await CreateAgentAsync("agent1", "1.0");
		await CreateAgentAsync("agent2", "1.0");
		await CreateAgentAsync("agent3", "2.0", "Canary=true");
		await CreateAgentAsync("agent4", "2.0", $"{KnownPropertyNames.SelfContained}=true");
		await CreateAgentAsync("agent7", "2.0", $"{KnownPropertyNames.ToolId}=Invalid/Tool");
		await AgentService.CreateAgentAsync(new CreateAgentOptions(new AgentId("agent5"), AgentMode.Dedicated, false, ""));
		// An agent which sends no version is stored with an empty one
		await CreateAgentAsync("agent9", "");

		// The agent cache does not include deleted agents
		IAgent deleted = await CreateAgentAsync("agent6", "1.0");
		Assert.IsNotNull(await deleted.TryDeleteAsync());

		await AgentService.TickAsync(CancellationToken.None);
		recorder.RecordObservableInstruments();

		Dictionary<(string?, string?, string?), double> counts = recorder.Get("horde.agent.software").ToDictionary(x => (x.GetTag("tool"), x.GetTag("version"), x.GetTag("online")), x => x.Value);
		Dictionary<(string?, string?, string?), double> expected = new Dictionary<(string?, string?, string?), double>
		{
			[("horde-agent", "1.0", "true")] = 2,
			[("horde-agent", "1.0", "false")] = 1,
			[("horde-agent", "unknown", "true")] = 1,
			[("horde-agent-canary", "2.0", "true")] = 1,
			// Self-contained agent without an OS family, and agent reporting an invalid tool id
			[("unknown", "2.0", "true")] = 2,
			[("horde-agent", "unknown", "false")] = 1,
		};
		CollectionAssert.AreEquivalent(expected, counts);
	}

	[TestMethod]
	public async Task CountsCompletedLeasesByPoolOutcomeAndAgentSoftwareAsync()
	{
		using MetricRecorder recorder = new MetricRecorder(Meter, OpenTelemetryMetricNames.LeaseComplete);

		IAgent agent = await CreateAgentAsync("agent1", "2.0", "Canary=true");
		SessionId sessionId = agent.SessionId!.Value;
		IAgent noVersionAgent = await CreateAgentAsync("agent2", "");

		await using (TaskSourceNotificationService service = ActivatorUtilities.CreateInstance<TaskSourceNotificationService>(ServiceProvider))
		{
			await service.StartAsync(CancellationToken.None);
			await CompleteLeaseAsync("000000000000000000000001", agent.Id, sessionId, new PoolId("pool1"), LeaseOutcome.Success, LeaseOutcomeReason.None);
			await CompleteLeaseAsync("000000000000000000000002", agent.Id, sessionId, null, LeaseOutcome.Cancelled, LeaseOutcomeReason.UserInitiated | LeaseOutcomeReason.ServerInitiated);
			await CompleteLeaseAsync("000000000000000000000003", new AgentId("missing"), sessionId, new PoolId("pool1"), LeaseOutcome.Failed, LeaseOutcomeReason.UnexpectedError);
			await CompleteLeaseAsync("000000000000000000000004", noVersionAgent.Id, noVersionAgent.SessionId!.Value, new PoolId("pool1"), LeaseOutcome.Success, LeaseOutcomeReason.None);

			// Waits for the queued notifications
			await service.StopAsync(CancellationToken.None);
		}

		string[] tagNames = ["pool", "type", "outcome", "reason", "tool", "version"];
		Dictionary<string, double> counts = recorder.Get(OpenTelemetryMetricNames.LeaseComplete).ToDictionary(x => String.Join(" | ", tagNames.Select(x.GetTag)), x => x.Value);
		Dictionary<string, double> expected = new Dictionary<string, double>
		{
			["pool1 | Restart | Success | None | horde-agent-canary | 2.0"] = 1,
			["none | Restart | Cancelled | UserInitiated, ServerInitiated | horde-agent-canary | 2.0"] = 1,
			["pool1 | Restart | Failed | UnexpectedError | unknown | unknown"] = 1,
			["pool1 | Restart | Success | None | horde-agent | unknown"] = 1,
		};
		CollectionAssert.AreEquivalent(expected, counts);
	}

	[TestMethod]
	[DataRow("Canary", DisplayName = "Bare property name")]
	[DataRow("Canary ~= '['", DisplayName = "Invalid regular expression")]
	public async Task ReportsUnknownToolWhenASoftwareConditionCannotBeEvaluatedAsync(string condition)
	{
		// Both parse as a condition, but throw when they are evaluated (InvalidOperationException and RegexParseException)
		ComputeConfig computeConfig = new ComputeConfig();
		computeConfig.Software.Add(new AgentSoftwareConfig { ToolId = s_canaryToolId, Condition = condition });

		GlobalConfig globalConfig = new GlobalConfig();
		globalConfig.Plugins.AddComputeConfig(computeConfig);
		await SetConfigAsync(globalConfig);

		using MetricRecorder recorder = new MetricRecorder(Meter, "horde.");

		IAgent agent = await CreateAgentAsync("agent1", "2.0", "Canary=true");
		await AgentService.TickAsync(CancellationToken.None);
		recorder.RecordObservableInstruments();
		Assert.AreEqual("unknown", recorder.Get("horde.agent.software").Single().GetTag("tool"));

		await using (TaskSourceNotificationService service = ActivatorUtilities.CreateInstance<TaskSourceNotificationService>(ServiceProvider))
		{
			await service.StartAsync(CancellationToken.None);
			await CompleteLeaseAsync("000000000000000000000001", agent.Id, agent.SessionId!.Value, null, LeaseOutcome.Success, LeaseOutcomeReason.None);
			await service.StopAsync(CancellationToken.None);
		}
		Assert.AreEqual("unknown", recorder.Get(OpenTelemetryMetricNames.LeaseComplete).Single().GetTag("tool"));
	}

	async Task CompleteLeaseAsync(string leaseId, AgentId agentId, SessionId sessionId, PoolId? poolId, LeaseOutcome outcome, LeaseOutcomeReason outcomeReason)
	{
		byte[] payload = Any.Pack(new RestartTask()).ToByteArray();
		await LeaseCollection.AddAsync(LeaseId.Parse(leaseId), null, "lease", agentId, sessionId, null, poolId, null, Clock.UtcNow, payload);
		Assert.IsTrue(await LeaseCollection.TrySetOutcomeAsync(LeaseId.Parse(leaseId), Clock.UtcNow, outcome, outcomeReason, null, null));
	}

	async Task<IAgent> CreateAgentAsync(string name, string version, params string[] properties)
	{
		IAgent agent = await AgentService.CreateAgentAsync(new CreateAgentOptions(new AgentId(name), AgentMode.Dedicated, false, ""));
		return await AgentService.CreateSessionAsync(agent, new RpcAgentCapabilities(properties), version);
	}
}
