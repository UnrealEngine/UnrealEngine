// Copyright Epic Games, Inc. All Rights Reserved.

using System.Net;
using EpicGames.Horde.Agents;
using HordeServer.Agents.Sessions;
using HordeServer.Agents;
using HordeServer.Server;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using StackExchange.Redis;

namespace HordeServer.Tests.Agents
{
	[TestClass]
	public class SessionConflictServiceTest : ComputeTestSetup
	{
		private readonly IRedisService _redisService;

		public SessionConflictServiceTest()
		{
			_redisService = GetRedisServiceSingleton();
		}

		private SessionConflictService CreateService(ComputeServerConfig? config = null)
		{
			IOptionsMonitor<ComputeServerConfig> configMonitor = config != null
				? new TestOptionsMonitor<ComputeServerConfig>(config)
				: ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeServerConfig>>();
			ILogger<SessionConflictService> logger = ServiceProvider.GetRequiredService<ILogger<SessionConflictService>>();
			return new SessionConflictService(_redisService, AgentCollection, configMonitor, logger);
		}

		private static readonly IPAddress s_ip1 = IPAddress.Parse("10.1.2.3");
		private static readonly IPAddress s_ip2 = IPAddress.Parse("10.1.2.4");

		[TestMethod]
		public async Task BelowThreshold_NoQuarantineAsync()
		{
			SessionConflictService service = CreateService(new ComputeServerConfig { SessionConflictEnabled = true });
			IAgent agent = await AgentCollection.AddAsync(new CreateAgentOptions(new AgentId("conflict-test-1"), AgentMode.Dedicated, false, ""));

			// Record 2 conflicts (threshold is 3)
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip1, CancellationToken.None);
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip2, CancellationToken.None);

			IAgent? updated = await AgentCollection.GetAsync(agent.Id);
			Assert.IsNotNull(updated);
			Assert.IsTrue(updated.Enabled, "Agent should still be enabled below threshold");
		}

		[TestMethod]
		public async Task AtThreshold_QuarantinesAgentAsync()
		{
			SessionConflictService service = CreateService(new ComputeServerConfig { SessionConflictEnabled = true });
			IAgent agent = await AgentCollection.AddAsync(new CreateAgentOptions(new AgentId("conflict-test-2"), AgentMode.Dedicated, false, ""));

			// Record 3 conflicts (hits threshold)
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip1, CancellationToken.None);
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip2, CancellationToken.None);
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip1, CancellationToken.None);

			IAgent? updated = await AgentCollection.GetAsync(agent.Id);
			Assert.IsNotNull(updated);
			Assert.IsFalse(updated.Enabled, "Agent should be disabled after reaching threshold");
			Assert.IsNotNull(updated.Comment);
			Assert.IsTrue(updated.Comment.StartsWith(SessionConflictService.CommentPrefix, StringComparison.Ordinal), $"Comment should start with prefix, was: {updated.Comment}");
			Assert.IsTrue(updated.Comment.Contains("10.1.2.3", StringComparison.Ordinal), "Comment should contain IP 1");
			Assert.IsTrue(updated.Comment.Contains("10.1.2.4", StringComparison.Ordinal), "Comment should contain IP 2");
		}

		[TestMethod]
		public async Task WindowExpiry_OldEventsNotCountedAsync()
		{
			ComputeServerConfig config = new ComputeServerConfig { SessionConflictEnabled = true, SessionConflictWindowSeconds = 300 };
			SessionConflictService service = CreateService(config);
			IAgent agent = await AgentCollection.AddAsync(new CreateAgentOptions(new AgentId("conflict-test-3"), AgentMode.Dedicated, false, ""));

			// Insert 2 events with timestamps well outside the window (10 minutes old)
			IDatabase db = _redisService.GetDatabase();
			RedisKey key = SessionConflictService.GetRedisKey(agent.Id);
			long expiredTicks = DateTimeOffset.UtcNow.AddSeconds(-600).Ticks;
			await db.SortedSetAddAsync(key, $"old1:{Guid.NewGuid():N}", expiredTicks);
			await db.SortedSetAddAsync(key, $"old2:{Guid.NewGuid():N}", expiredTicks);

			// Record 1 more conflict via the service (triggers pruning of old entries)
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip1, CancellationToken.None);

			// Only 1 event should remain in the window (below threshold of 3)
			long count = await db.SortedSetLengthAsync(key);
			Assert.AreEqual(1, count, "Only the fresh event should remain after pruning");

			IAgent? updated = await AgentCollection.GetAsync(agent.Id);
			Assert.IsNotNull(updated);
			Assert.IsTrue(updated.Enabled, "Agent should still be enabled when old events were pruned");
		}

		[TestMethod]
		public async Task AlreadyDisabled_IdempotentAsync()
		{
			SessionConflictService service = CreateService(new ComputeServerConfig { SessionConflictEnabled = true });
			IAgent agent = await AgentCollection.AddAsync(new CreateAgentOptions(new AgentId("conflict-test-4"), AgentMode.Dedicated, false, ""));

			// Pre-disable the agent with a custom comment
			agent = (await agent.TryUpdateAsync(new UpdateAgentOptions(Enabled: false, Comment: "manually disabled")))!;
			Assert.IsFalse(agent.Enabled);

			// Record 3+ conflicts (would normally trigger quarantine)
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip1, CancellationToken.None);
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip2, CancellationToken.None);
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip1, CancellationToken.None);

			IAgent? updated = await AgentCollection.GetAsync(agent.Id);
			Assert.IsNotNull(updated);
			Assert.IsFalse(updated.Enabled);
			Assert.AreEqual("manually disabled", updated.Comment, "Comment should be unchanged when agent was already disabled");
		}

		[TestMethod]
		public async Task Disabled_NoRecordingAsync()
		{
			ComputeServerConfig disabledConfig = new ComputeServerConfig { SessionConflictEnabled = false };
			SessionConflictService service = CreateService(disabledConfig);
			IAgent agent = await AgentCollection.AddAsync(new CreateAgentOptions(new AgentId("conflict-test-5"), AgentMode.Dedicated, false, ""));

			// Record 3+ conflicts with feature disabled
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip1, CancellationToken.None);
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip2, CancellationToken.None);
			await service.RecordConflictAsync(agent.Id, SessionIdUtils.GenerateNewId(), SessionIdUtils.GenerateNewId(), s_ip1, CancellationToken.None);

			IAgent? updated = await AgentCollection.GetAsync(agent.Id);
			Assert.IsNotNull(updated);
			Assert.IsTrue(updated.Enabled, "Agent should remain enabled when feature is disabled");
		}
	}
}
