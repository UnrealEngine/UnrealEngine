// Copyright Epic Games, Inc. All Rights Reserved.

using System.Net;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Sessions;
using HordeServer.Server;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using StackExchange.Redis;

namespace HordeServer.Agents
{
	/// <summary>
	/// Detects session conflict flip-flops (e.g. cloned VMs sharing an agent ID)
	/// and auto-quarantines the agent after a configurable threshold.
	/// </summary>
	public class SessionConflictService
	{
		/// <summary>
		/// Prefix used in agent comments when quarantining due to session conflicts.
		/// Also used by AgentReportService to identify these agents.
		/// </summary>
		public const string CommentPrefix = "[session-conflict]";

		readonly IRedisService _redisService;
		readonly IAgentCollection _agentCollection;
		readonly IOptionsMonitor<ComputeServerConfig> _serverConfig;
		readonly ILogger _logger;

		/// <summary>
		/// Constructor
		/// </summary>
		public SessionConflictService(IRedisService redisService, IAgentCollection agentCollection, IOptionsMonitor<ComputeServerConfig> serverConfig, ILogger<SessionConflictService> logger)
		{
			_redisService = redisService;
			_agentCollection = agentCollection;
			_serverConfig = serverConfig;
			_logger = logger;
		}

		internal static RedisKey GetRedisKey(AgentId agentId) => new RedisKey($"session-conflict:{agentId}");

		// Member format: "{staleSessionId}:{currentSessionId}:{sanitizedIp}:{uniqueId}"
		// SessionId is a hex BinaryId (no colons), and IPv6 colons are replaced with underscores.
		static string CreateMember(SessionId staleSessionId, SessionId? currentSessionId, IPAddress? remoteIp)
		{
			string sanitizedIp = remoteIp?.ToString().Replace(':', '_') ?? "unknown";
			return $"{staleSessionId}:{currentSessionId}:{sanitizedIp}:{Guid.NewGuid():N}";
		}

		static string ParseIpFromMember(string member)
		{
			string[] parts = member.Split(':');
			return parts.Length >= 3 ? parts[2].Replace('_', ':') : "unknown";
		}

		/// <summary>
		/// Records a session conflict event and quarantines the agent if the threshold is exceeded.
		/// </summary>
		/// <param name="agentId">The agent experiencing the conflict</param>
		/// <param name="staleSessionId">The session ID that the caller tried to use</param>
		/// <param name="currentSessionId">The actual current session ID on the agent</param>
		/// <param name="remoteIp">IP address of the caller</param>
		/// <param name="cancellationToken">Cancellation token</param>
		public async Task RecordConflictAsync(AgentId agentId, SessionId staleSessionId, SessionId? currentSessionId, IPAddress? remoteIp, CancellationToken cancellationToken)
		{
			ComputeServerConfig config = _serverConfig.CurrentValue;
			if (!config.SessionConflictEnabled)
			{
				return;
			}

			IDatabase db = _redisService.GetDatabase();
			RedisKey key = GetRedisKey(agentId);
			TimeSpan window = TimeSpan.FromSeconds(config.SessionConflictWindowSeconds);

			long nowTicks = DateTimeOffset.UtcNow.Ticks;
			string member = CreateMember(staleSessionId, currentSessionId, remoteIp);

			// Add event and prune old entries
			await db.SortedSetAddAsync(key, member, nowTicks);
			await db.SortedSetRemoveRangeByScoreAsync(key, double.NegativeInfinity, nowTicks - window.Ticks);
			TimeSpan ttl = window + window;
			await db.KeyExpireAsync(key, ttl);

			long count = await db.SortedSetLengthAsync(key);
			if (count < config.SessionConflictThreshold)
			{
				return;
			}

			// Collect distinct IPs from recent events for the quarantine comment
			SortedSetEntry[] entries = await db.SortedSetRangeByScoreWithScoresAsync(key);
			HashSet<string> ips = new HashSet<string>(StringComparer.Ordinal);
			foreach (SortedSetEntry entry in entries)
			{
				ips.Add(ParseIpFromMember(entry.Element.ToString()));
			}

			string ipList = String.Join(", ", ips.Order());
			string comment = $"{CommentPrefix} Auto-quarantined: session flip-flop detected ({count} conflicts). IPs: {ipList}. Time: {DateTimeOffset.UtcNow:O}. Re-enable after investigating duplicate agent IDs.";

			// Quarantine the agent with retry for optimistic concurrency
			for (int attempt = 0; attempt < 5; attempt++)
			{
				IAgent? agent = await _agentCollection.GetAsync(agentId, cancellationToken);
				if (agent == null)
				{
					break;
				}

				if (!agent.Enabled)
				{
					break; // Already disabled, nothing to do
				}

				IAgent? updated = await agent.TryUpdateAsync(new UpdateAgentOptions(Enabled: false, Comment: comment), cancellationToken);
				if (updated != null)
				{
					_logger.LogWarning("Agent {AgentId} quarantined due to session conflict flip-flop ({Count} conflicts in {Window}s). IPs: {IpList}", agentId, count, config.SessionConflictWindowSeconds, ipList);

					// Clean up Redis key after successful quarantine
					await db.KeyDeleteAsync(key);
					return;
				}
			}

			_logger.LogWarning("Failed to quarantine agent {AgentId} after 5 attempts", agentId);
		}
	}
}
