// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;
using EpicGames.Horde;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Pools;
using HordeServer.Agents;
using HordeServer.Agents.Pools;
using HordeServer.Configuration;

using HordeServer.Utilities;
using Microsoft.AspNetCore.Authorization;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace HordeServer.Server
{
	/// <summary>
	/// Controller managing pools-related server commands
	/// </summary>
	[ApiController]
	[Authorize]
	[Route("[controller]")]
	public class PoolsServerController : HordeControllerBase
	{
		static readonly JsonSerializerOptions s_compactJsonOptions = new JsonSerializerOptions { WriteIndented = false };

		readonly IServiceProvider _serviceProvider;
		readonly IOptionsSnapshot<ComputeConfig> _computeConfig;
		readonly ILogger<PoolsServerController> _logger;

		/// <summary>
		/// Constructor
		/// </summary>
		public PoolsServerController(IServiceProvider serviceProvider, IOptionsSnapshot<ComputeConfig> computeConfig, ILogger<PoolsServerController> logger)
		{
			_serviceProvider = serviceProvider;
			_computeConfig = computeConfig;
			_logger = logger;
		}

		/// <summary>
		/// Converts all legacy pools into config entries
		/// </summary>
		[HttpGet]
		[Route("/api/v1/server/migrate/pool-config")]
		public async Task<ActionResult<object>> MigratePoolsAsync([FromQuery] int? minAgents = null, [FromQuery] int? maxAgents = null, CancellationToken cancellationToken = default)
		{
			if (!_computeConfig.Value.Authorize(PoolAclAction.ListPools, User))
			{
				return Forbid(PoolAclAction.ListPools);
			}

			IPoolCollection poolCollection = _serviceProvider.GetRequiredService<IPoolCollection>();
			List<IPoolConfig> poolConfigs = (await poolCollection.GetConfigsAsync(cancellationToken)).ToList();
			HashSet<PoolId> removePoolIds = _computeConfig.Value.Pools.Select(x => x.Id).ToHashSet();
			poolConfigs.RemoveAll(x => removePoolIds.Contains(x.Id));

			if (minAgents != null || maxAgents != null)
			{
				IAgentCollection agentCollection = _serviceProvider.GetRequiredService<IAgentCollection>();

				Dictionary<PoolId, int> poolIdToCount = new Dictionary<PoolId, int>();

				await foreach (IAgent agent in agentCollection.FindAsync(cancellationToken: cancellationToken))
				{
					foreach (PoolId poolId in agent.Pools)
					{
						int count;
						if (!poolIdToCount.TryGetValue(poolId, out count))
						{
							count = 0;
						}
						poolIdToCount[poolId] = count + 1;
					}
				}

				if (minAgents != null && minAgents.Value > 0)
				{
					poolConfigs.RemoveAll(x => !poolIdToCount.TryGetValue(x.Id, out int count) || count < minAgents.Value);
				}
				if (maxAgents != null)
				{
					poolConfigs.RemoveAll(x => poolIdToCount.TryGetValue(x.Id, out int count) && count > maxAgents.Value);
				}
			}

			List<PoolConfig> configs = new List<PoolConfig>();
			foreach (IPoolConfig currentConfig in poolConfigs.OrderBy(x => x.Id.Id.Text))
			{
				PoolConfig config = new PoolConfig();
				config.Id = currentConfig.Id;
				config.Name = currentConfig.Name;
				config.Condition = currentConfig.Condition;
				if (currentConfig.Properties != null && currentConfig.Properties.Count > 0 && (currentConfig.Properties.Count != 0 && (currentConfig.Properties.First().Key != "color" && currentConfig.Properties.First().Value != "0")))
				{
					config.Properties = new Dictionary<string, string>(currentConfig.Properties);
				}
				config.EnableAutoscaling = currentConfig.EnableAutoscaling;
				config.MinAgents = currentConfig.MinAgents;
				config.NumReserveAgents = currentConfig.NumReserveAgents;
				config.ConformInterval = currentConfig.ConformInterval;
				config.ScaleInCooldown = currentConfig.ScaleInCooldown;
				config.ScaleOutCooldown = currentConfig.ScaleOutCooldown;
				config.ShutdownIfDisabledGracePeriod = currentConfig.ShutdownIfDisabledGracePeriod;
#pragma warning disable CS0618 // Type or member is obsolete
				config.SizeStrategy = currentConfig.SizeStrategy;
#pragma warning restore CS0618 // Type or member is obsolete
				if (currentConfig.SizeStrategies != null && currentConfig.SizeStrategies.Count > 0)
				{
					config.SizeStrategies = currentConfig.SizeStrategies.ToList();
				}
				if (currentConfig.FleetManagers != null && currentConfig.FleetManagers.Count > 0)
				{
					config.FleetManagers = currentConfig.FleetManagers.ToList();
				}
				config.LeaseUtilizationSettings = currentConfig.LeaseUtilizationSettings;
				config.JobQueueSettings = currentConfig.JobQueueSettings;
				configs.Add(config);
			}

			var response = new { Pools = configs };
			if (_computeConfig.Value.VersionEnum >= ConfigVersion.IncrementalPoolMigration)
			{
				int configPoolCount = _computeConfig.Value.Pools.Count;
				_logger.LogInformation(
					"Pool migration status: {ConfigPools} in config, {DbPools} remaining in database",
					configPoolCount, response.Pools.Count);
			}
			return response;
		}

		/// <summary>
		/// Returns pool migration status with per-pool details, field diffs, and recommendations.
		/// </summary>
		[HttpGet]
		[Route("/api/v1/server/migrate/pool-status")]
		public async Task<ActionResult<GetPoolMigrationStatusResponse>> GetPoolMigrationStatusAsync(CancellationToken cancellationToken)
		{
			if (!_computeConfig.Value.Authorize(PoolAclAction.ListPools, User))
			{
				return Forbid(PoolAclAction.ListPools);
			}

			ComputeConfig computeConfig = _computeConfig.Value;
			Dictionary<PoolId, PoolConfig> configPoolLookup = computeConfig.Pools.GroupBy(x => x.Id).ToDictionary(g => g.Key, g => g.First());

			IPoolCollection poolCollection = _serviceProvider.GetRequiredService<IPoolCollection>();
			IReadOnlyList<IPoolConfig> dbPools = await poolCollection.GetDatabasePoolConfigsAsync(cancellationToken);
			Dictionary<PoolId, IPoolConfig> dbPoolLookup = dbPools.GroupBy(x => x.Id).ToDictionary(g => g.Key, g => g.First());

			// Get agent stats for classification
			Dictionary<PoolId, (int Total, int Online)> agentStats = await GetAgentStatsAsync(cancellationToken);

			// Classify pools
			HashSet<PoolId> shadowIds = new HashSet<PoolId>(configPoolLookup.Keys);
			shadowIds.IntersectWith(dbPoolLookup.Keys);

			HashSet<PoolId> dbOnlyIds = new HashSet<PoolId>(dbPoolLookup.Keys);
			dbOnlyIds.ExceptWith(configPoolLookup.Keys);

			// Build shadow pool details
			List<ShadowPoolInfo> shadowPools = new List<ShadowPoolInfo>();
			int identicalShadowCount = 0;
			int differingShadowCount = 0;
			foreach (PoolId id in shadowIds.OrderBy(x => x.ToString()))
			{
				PoolConfig configPool = configPoolLookup[id];
				IPoolConfig dbPool = dbPoolLookup[id];
				agentStats.TryGetValue(id, out (int Total, int Online) stats);

				Dictionary<string, FieldDiffEntry>? fieldDiffs = ComparePoolFields(configPool, dbPool);
				bool fieldsMatch = fieldDiffs == null || fieldDiffs.Count == 0;
				if (fieldsMatch)
				{
					identicalShadowCount++;
				}
				else
				{
					differingShadowCount++;
				}

				shadowPools.Add(new ShadowPoolInfo
				{
					Id = id.ToString(),
					Name = configPool.Name,
					AgentCount = stats.Total,
					OnlineAgents = stats.Online,
					Classification = ClassifyPool(stats.Total, stats.Online, configPool),
					FieldsMatch = fieldsMatch,
					FieldDiffs = fieldsMatch ? null : fieldDiffs,
					Action = fieldsMatch
						? "Remove from database (DB copy is identical)"
						: "Review differences — config takes precedence at runtime"
				});
			}

			// Build DB-only pool details
			List<DbOnlyPoolInfo> dbOnlyPools = new List<DbOnlyPoolInfo>();
			foreach (PoolId id in dbOnlyIds.OrderBy(x => x.ToString()))
			{
				IPoolConfig dbPool = dbPoolLookup[id];
				agentStats.TryGetValue(id, out (int Total, int Online) stats);
				string classification = ClassifyPool(stats.Total, stats.Online, dbPool);

				dbOnlyPools.Add(new DbOnlyPoolInfo
				{
					Id = id.ToString(),
					Name = dbPool.Name,
					AgentCount = stats.Total,
					OnlineAgents = stats.Online,
					Classification = classification,
					Action = classification == "dead"
						? "Consider removing (no active agents)"
						: "Add to config files"
				});
			}

			// Calculate progress
			int totalPools = configPoolLookup.Count + dbOnlyIds.Count;
			double migrationPercent = totalPools > 0
				? Math.Round(100.0 * configPoolLookup.Count / totalPools, 1)
				: 0;

			// Build recommendations
			List<string> recommendations = new List<string>();
			if (identicalShadowCount > 0)
			{
				recommendations.Add($"{identicalShadowCount} shadow pools have identical DB entries — safe to delete from database.");
			}
			if (dbOnlyIds.Count > 0)
			{
				recommendations.Add($"{dbOnlyIds.Count} DB-only pools remain. Use migrate/pool-config to export them.");
			}
			if (differingShadowCount > 0)
			{
				recommendations.Add($"{differingShadowCount} shadow pools have differing fields — review before deleting DB entries.");
			}

			return new GetPoolMigrationStatusResponse
			{
				Version = (int)computeConfig.VersionEnum,
				Progress = new PoolMigrationProgressInfo
				{
					TotalPools = totalPools,
					ConfigManaged = configPoolLookup.Count,
					DbOnly = dbOnlyIds.Count,
					Shadow = shadowIds.Count,
					MigrationPercent = migrationPercent
				},
				Recommendations = recommendations,
				ShadowPools = shadowPools,
				DbOnlyPools = dbOnlyPools
			};
		}

		/// <summary>
		/// Get agent counts per pool using AgentService (cached) or fallback to IAgentCollection.
		/// </summary>
		async Task<Dictionary<PoolId, (int Total, int Online)>> GetAgentStatsAsync(CancellationToken cancellationToken)
		{
			Dictionary<PoolId, (int Total, int Online)> stats = new Dictionary<PoolId, (int Total, int Online)>();

			AgentService? agentService = _serviceProvider.GetService<AgentService>();
			if (agentService != null)
			{
				IReadOnlyList<IAgent> agents = await agentService.GetCachedAgentsAsync(cancellationToken);
				foreach (IAgent agent in agents)
				{
					bool isOnline = agent.Status == AgentStatus.Ok || agent.Status == AgentStatus.Busy;
					foreach (PoolId poolId in agent.Pools)
					{
						if (!stats.TryGetValue(poolId, out (int Total, int Online) current))
						{
							current = (0, 0);
						}
						stats[poolId] = (current.Total + 1, current.Online + (isOnline ? 1 : 0));
					}
				}
			}
			else
			{
				// Fallback: use IAgentCollection directly (slower)
				IAgentCollection? agentCollection = _serviceProvider.GetService<IAgentCollection>();
				if (agentCollection != null)
				{
					await foreach (IAgent agent in agentCollection.FindAsync(cancellationToken: cancellationToken))
					{
						bool isOnline = agent.Status == AgentStatus.Ok || agent.Status == AgentStatus.Busy;
						foreach (PoolId poolId in agent.Pools)
						{
							if (!stats.TryGetValue(poolId, out (int Total, int Online) current))
							{
								current = (0, 0);
							}
							stats[poolId] = (current.Total + 1, current.Online + (isOnline ? 1 : 0));
						}
					}
				}
			}

			return stats;
		}

		/// <summary>
		/// Classify a pool as active, dead, or suspicious based on agent counts.
		/// </summary>
		static string ClassifyPool(int totalAgents, int onlineAgents, IPoolConfig poolConfig)
		{
			if (totalAgents == 0)
			{
				return "dead";
			}
			if (onlineAgents == 0)
			{
				bool hasFleet = poolConfig.FleetManagers != null && poolConfig.FleetManagers.Count > 0;
				return hasFleet ? "active" : "suspicious";
			}
			return "active";
		}

		/// <summary>
		/// Compare config and DB pool fields, returning diffs. Returns null if identical.
		/// Note: config pools have had MergeDefaults applied (inheritance resolved), while DB pools have not.
		/// </summary>
		static Dictionary<string, FieldDiffEntry>? ComparePoolFields(IPoolConfig configPool, IPoolConfig dbPool)
		{
			Dictionary<string, FieldDiffEntry> diffs = new Dictionary<string, FieldDiffEntry>();

			CompareField(diffs, "name", configPool.Name, dbPool.Name);
			CompareField(diffs, "condition", configPool.Condition?.Text, dbPool.Condition?.Text);
			CompareField(diffs, "enableAutoscaling", configPool.EnableAutoscaling, dbPool.EnableAutoscaling);
			CompareField(diffs, "minAgents", configPool.MinAgents, dbPool.MinAgents);
			CompareField(diffs, "numReserveAgents", configPool.NumReserveAgents, dbPool.NumReserveAgents);
			CompareField(diffs, "conformInterval", configPool.ConformInterval?.ToString(), dbPool.ConformInterval?.ToString());
			CompareField(diffs, "scaleOutCooldown", configPool.ScaleOutCooldown?.ToString(), dbPool.ScaleOutCooldown?.ToString());
			CompareField(diffs, "scaleInCooldown", configPool.ScaleInCooldown?.ToString(), dbPool.ScaleInCooldown?.ToString());
			CompareField(diffs, "shutdownIfDisabledGracePeriod", configPool.ShutdownIfDisabledGracePeriod?.ToString(), dbPool.ShutdownIfDisabledGracePeriod?.ToString());
			CompareField(diffs, "leaseUtilizationSettings", Serialize(configPool.LeaseUtilizationSettings), Serialize(dbPool.LeaseUtilizationSettings));
			CompareField(diffs, "jobQueueSettings", Serialize(configPool.JobQueueSettings), Serialize(dbPool.JobQueueSettings));
			CompareJsonField(diffs, "properties", configPool.Properties, dbPool.Properties);
			CompareJsonField(diffs, "sizeStrategies", configPool.SizeStrategies, dbPool.SizeStrategies);
			CompareJsonField(diffs, "fleetManagers", configPool.FleetManagers, dbPool.FleetManagers);

			return diffs.Count > 0 ? diffs : null;
		}

		static void CompareField(Dictionary<string, FieldDiffEntry> diffs, string fieldName, object? configValue, object? dbValue)
		{
			if (!Equals(configValue, dbValue))
			{
				diffs[fieldName] = new FieldDiffEntry { Config = configValue, Db = dbValue };
			}
		}

		static void CompareJsonField(Dictionary<string, FieldDiffEntry> diffs, string fieldName, object? configValue, object? dbValue)
		{
			string configJson = Serialize(configValue);
			string dbJson = Serialize(dbValue);
			if (configJson != dbJson)
			{
				diffs[fieldName] = new FieldDiffEntry { Config = configValue, Db = dbValue };
			}
		}

		static string Serialize(object? value)
		{
			if (value == null)
			{
				return "null";
			}
			return JsonSerializer.Serialize(value, s_compactJsonOptions);
		}

		/// <summary>
		/// Diff a shelved P4 changelist's pool configs against the current database.
		/// Resolves the CL through the full config pipeline (includes, macros, inheritance).
		/// </summary>
		[HttpGet]
		[Route("/api/v1/server/migrate/pool-diff")]
		public async Task<ActionResult<object>> GetPoolDiffAsync([FromQuery] int cl, [FromQuery] string? cluster = null, CancellationToken cancellationToken = default)
		{
			if (!_computeConfig.Value.Authorize(PoolAclAction.ListPools, User))
			{
				return Forbid(PoolAclAction.ListPools);
			}

			// Resolve IChangelistFileReader (lives in Build plugin — may not be registered)
			IChangelistFileReader? fileReader = _serviceProvider.GetService<IChangelistFileReader>();
			if (fileReader == null)
			{
				return StatusCode(501, new { Error = "Changelist diff requires Perforce integration (HordeServer.Build plugin). This feature is not available in the current deployment." });
			}

			// Read shelved files
			Dictionary<Uri, byte[]> files;
			try
			{
				files = await fileReader.ReadChangelistFilesAsync(cl, cluster, cancellationToken);
			}
			catch (ChangelistNotFoundException ex)
			{
				return NotFound(new { Error = ex.Message });
			}

			if (files.Count == 0)
			{
				return Ok(new
				{
					Changelist = cl,
					Files = Array.Empty<object>(),
					ValidationError = (string?)null,
					CurrentConfigPoolCount = _computeConfig.Value.Pools.Count,
					ProposedConfigPoolCount = _computeConfig.Value.Pools.Count,
					NewPools = Array.Empty<object>(),
					DirectlyModifiedPools = Array.Empty<object>(),
					TemplateAffectedPools = Array.Empty<object>(),
					MigratingPools = Array.Empty<object>(),
					RemovedPools = Array.Empty<object>(),
					RemainingDbPools = Array.Empty<object>(),
					Summary = new { NewPoolCount = 0, DirectlyModifiedCount = 0, TemplateAffectedCount = 0, MigratingPoolCount = 0, MigratingWithDiffsCount = 0, RemovedPoolCount = 0, RemainingDbPoolCount = 0, CoverageAfterCl = "0%" }
				});
			}

			// Resolve proposed config through full pipeline
			IConfigService configService = _serviceProvider.GetRequiredService<IConfigService>();
			ConfigResolveResult resolveResult = await configService.ResolveWithOverridesAsync(files, cancellationToken);

			if (resolveResult.Error != null)
			{
				return Ok(new
				{
					Changelist = cl,
					Files = files.Keys.Select(u => new { DepotPath = u.AbsolutePath, ConfigUri = u.ToString() }).ToList(),
					Warnings = resolveResult.Warnings,
					ValidationError = resolveResult.Error
				});
			}

			// Extract pools from resolved configs
			ComputeConfig proposedComputeConfig = resolveResult.Plugins!.GetComputeConfig();
			Dictionary<PoolId, PoolConfig> proposedPools = proposedComputeConfig.Pools.GroupBy(x => x.Id).ToDictionary(g => g.Key, g => g.First());

			ComputeConfig currentComputeConfig = _computeConfig.Value;
			Dictionary<PoolId, PoolConfig> currentPools = currentComputeConfig.Pools.GroupBy(x => x.Id).ToDictionary(g => g.Key, g => g.First());

			// Load DB pools
			IPoolCollection poolCollection = _serviceProvider.GetRequiredService<IPoolCollection>();
			IReadOnlyList<IPoolConfig> dbPools = await poolCollection.GetDatabasePoolConfigsAsync(cancellationToken);
			Dictionary<PoolId, IPoolConfig> dbPoolLookup = dbPools.GroupBy(x => x.Id).ToDictionary(g => g.Key, g => g.First());

			// Extract pool IDs from CL files (pre-pipeline) for direct vs inherited change detection
			HashSet<PoolId> directlyInClPoolIds = ExtractPoolIdsFromRawFiles(files);

			// Diff proposed vs current
			List<object> newPools = new List<object>();
			List<object> directlyModifiedPools = new List<object>();
			List<object> templateAffectedPools = new List<object>();
			List<object> migratingPools = new List<object>();
			int migratingWithDiffsCount = 0;

			foreach ((PoolId poolId, PoolConfig proposedPool) in proposedPools)
			{
				if (!currentPools.ContainsKey(poolId) && !dbPoolLookup.ContainsKey(poolId))
				{
					// New pool
					newPools.Add(new { Id = poolId.ToString(), Name = proposedPool.Name });
				}
				else if (!currentPools.ContainsKey(poolId) && dbPoolLookup.ContainsKey(poolId))
				{
					// Migrating pool (DB -> config)
					IPoolConfig dbPool = dbPoolLookup[poolId];
					Dictionary<string, FieldDiffEntry>? dbDiffs = ComparePoolFields(proposedPool, dbPool);
					bool fieldsMatch = dbDiffs == null || dbDiffs.Count == 0;
					if (!fieldsMatch)
					{
						migratingWithDiffsCount++;
					}
					migratingPools.Add(new
					{
						Id = poolId.ToString(),
						Name = proposedPool.Name,
						FieldsMatch = fieldsMatch,
						DbDiffs = dbDiffs
					});
				}
				else if (currentPools.TryGetValue(poolId, out PoolConfig? currentPool))
				{
					// Pool exists in both proposed and current config — check for changes
					Dictionary<string, FieldDiffEntry>? configDiffs = ComparePoolFields(proposedPool, currentPool);
					if (configDiffs != null && configDiffs.Count > 0)
					{
						if (directlyInClPoolIds.Contains(poolId))
						{
							directlyModifiedPools.Add(new
							{
								Id = poolId.ToString(),
								Name = proposedPool.Name,
								ConfigDiffs = configDiffs
							});
						}
						else
						{
							templateAffectedPools.Add(new
							{
								Id = poolId.ToString(),
								Name = proposedPool.Name,
								TemplateId = proposedPool.Base?.ToString(),
								ConfigDiffs = configDiffs,
								Note = proposedPool.Base != null
									? $"Inherited change from template '{proposedPool.Base}'"
									: "Inherited change from template"
							});
						}
					}
				}
			}

			// Pools removed from config by this CL
			List<object> removedPools = currentPools.Keys
				.Where(id => !proposedPools.ContainsKey(id))
				.OrderBy(id => id.ToString())
				.Select(id => new { Id = id.ToString(), Name = currentPools[id].Name } as object)
				.ToList();

			// Remaining DB-only pools
			List<object> remainingDbPools = dbPoolLookup.Keys
				.Where(id => !proposedPools.ContainsKey(id))
				.OrderBy(id => id.ToString())
				.Select(id => new { Id = id.ToString(), Name = dbPoolLookup[id].Name } as object)
				.ToList();

			int totalAfterCl = proposedPools.Count + remainingDbPools.Count;
			string coverage = totalAfterCl > 0
				? $"{Math.Round(100.0 * proposedPools.Count / totalAfterCl, 1)}%"
				: "0%";

			return Ok(new
			{
				Changelist = cl,
				Files = files.Keys.Select(u => new { DepotPath = u.AbsolutePath, ConfigUri = u.ToString() }).ToList(),
				UnreadFiles = resolveResult.UnreadFiles.Select(u => u.ToString()).ToList(),
				Warnings = resolveResult.Warnings,
				ValidationError = (string?)null,
				CurrentConfigPoolCount = currentPools.Count,
				ProposedConfigPoolCount = proposedPools.Count,
				NewPools = newPools,
				DirectlyModifiedPools = directlyModifiedPools,
				TemplateAffectedPools = templateAffectedPools,
				MigratingPools = migratingPools,
				RemovedPools = removedPools,
				RemainingDbPools = remainingDbPools,
				Summary = new
				{
					NewPoolCount = newPools.Count,
					DirectlyModifiedCount = directlyModifiedPools.Count,
					TemplateAffectedCount = templateAffectedPools.Count,
					MigratingPoolCount = migratingPools.Count,
					MigratingWithDiffsCount = migratingWithDiffsCount,
					RemovedPoolCount = removedPools.Count,
					RemainingDbPoolCount = remainingDbPools.Count,
					CoverageAfterCl = coverage
				}
			});
		}

		/// <summary>
		/// Extract pool IDs from raw config files (pre-pipeline) for direct vs inherited change detection.
		/// </summary>
		static HashSet<PoolId> ExtractPoolIdsFromRawFiles(Dictionary<Uri, byte[]> files)
		{
			HashSet<PoolId> poolIds = new HashSet<PoolId>();
			foreach ((Uri _, byte[] data) in files)
			{
				try
				{
					using JsonDocument doc = JsonDocument.Parse(data);
					if (doc.RootElement.TryGetProperty("pools", out JsonElement poolsElement)
						|| doc.RootElement.TryGetProperty("Pools", out poolsElement))
					{
						foreach (JsonElement poolElement in poolsElement.EnumerateArray())
						{
							string? id = null;
							if (poolElement.TryGetProperty("id", out JsonElement idElement)
								|| poolElement.TryGetProperty("Id", out idElement))
							{
								id = idElement.GetString();
							}
							else if (poolElement.TryGetProperty("name", out JsonElement nameElement)
								|| poolElement.TryGetProperty("Name", out nameElement))
							{
								// Fallback: derive ID from name using StringId.Sanitize (matches PoolConfig.Id generation)
								string? name = nameElement.GetString();
								if (!String.IsNullOrEmpty(name))
								{
									id = StringId.Sanitize(name).ToString();
								}
							}
							if (!String.IsNullOrEmpty(id))
							{
								poolIds.Add(new PoolId(id));
							}
						}
					}
				}
				catch (JsonException)
				{
					// Skip files that aren't valid JSON
				}
			}
			return poolIds;
		}
	}
}
