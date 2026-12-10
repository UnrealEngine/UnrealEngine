// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.DataStore;

/// <summary>Runs retention and dehydration independently of pending segment flushing.</summary>
public sealed class DataStoreRetentionService : PollingService<object>
{
	private readonly IDataStoreTableLogService _logs;
	private readonly IDataStoreTableService _tables;
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly INamespacePolicyResolver _policies;
	private readonly DataStoreSpeculativeHydrationService _hydration;
	private readonly ILogger<DataStoreRetentionService> _logger;
	private readonly DataStoreSweep _sweep = new("datastore.retention.sweep");

	public DataStoreRetentionService(IDataStoreTableLogService logs, IDataStoreTableService tables, IOptionsMonitor<DataStoreSettings> settings,
		INamespacePolicyResolver policies, DataStoreSpeculativeHydrationService hydration, ILogger<DataStoreRetentionService> logger)
		: this(logs, tables, settings, policies, hydration, logger, TimeSpan.FromMinutes(5))
	{
	}

	internal DataStoreRetentionService(IDataStoreTableLogService logs, IDataStoreTableService tables, IOptionsMonitor<DataStoreSettings> settings,
		INamespacePolicyResolver policies, DataStoreSpeculativeHydrationService hydration, ILogger<DataStoreRetentionService> logger, TimeSpan interval)
		: base(nameof(DataStoreRetentionService), interval, new object(), logger)
	{
		_logs = logs;
		_tables = tables;
		_settings = settings;
		_policies = policies;
		_hydration = hydration;
		_logger = logger;
	}

	protected override bool ShouldStartPolling() => _settings.CurrentValue.Enabled;

	protected override Task OnStartingAsync(object state)
	{
		if (_settings.CurrentValue.Enabled)
		{
			_sweep.Start();
		}
		return Task.CompletedTask;
	}

	protected override async Task OnStoppingAsync(object state, CancellationToken cancellationToken)
	{
		await _sweep.StopAsync();
		_sweep.Dispose();
	}

	public override async Task<bool> OnPollAsync(object state, CancellationToken cancellationToken)
	{
		if (!_settings.CurrentValue.Enabled || !_sweep.TryBegin())
		{
			return false;
		}

		int collected = 0;
		int dehydrated = 0;
		int failed = 0;
		using CancellationTokenSource stopping = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken, _sweep.StoppingToken);
		CancellationToken token = stopping.Token;
		try
		{
			foreach (IDataStoreTableLog log in _logs.GetAllLogs())
			{
				token.ThrowIfCancellationRequested();
				try
				{
					await _tables.RunGarbageCollectionAsync(log.Type, log.Keyspace, log.Prefix, token);
					collected++;
				}
				catch (OperationCanceledException) when (token.IsCancellationRequested)
				{
					throw;
				}
				catch (Exception exception)
				{
					failed++;
					_logger.LogError(exception, "DataStore retention failed for {Type} {Keyspace} {Prefix}", log.Type, log.Keyspace, log.Prefix);
				}
			}

			if (_settings.CurrentValue.DehydrationEnabled)
			{
				foreach (IDataStoreTableLog log in _logs.GetAllLogs())
				{
					token.ThrowIfCancellationRequested();
					if (log.Type != TableType.Ref)
					{
						continue;
					}
					try
					{
						NamespacePolicy policy = _policies.GetPoliciesForNs(log.Keyspace.ToNamespaceId());
						bool protectedFromDehydration = _hydration.ProtectsFromDehydration(log.Type, log.Keyspace, log.Prefix);
						if (DataStoreTableLogService.ShouldDehydratePartition(log.Type, _settings.CurrentValue.DehydrationEnabled, protectedFromDehydration, policy, out TimeSpan idleThreshold) &&
							await _tables.DehydratePrefixIfIdleAsync(log.Type, log.Keyspace, log.Prefix, idleThreshold, token))
						{
							dehydrated++;
							_logger.LogInformation("Dehydrated idle partition {Type} {Keyspace} {Prefix} after {IdleThreshold} of inactivity", log.Type, log.Keyspace, log.Prefix, idleThreshold);
						}
					}
					catch (NamespaceNotFoundException)
					{
						// Unknown namespaces have no dehydration policy.
					}
					catch (OperationCanceledException) when (token.IsCancellationRequested)
					{
						throw;
					}
					catch (Exception exception)
					{
						failed++;
						_logger.LogError(exception, "DataStore dehydration failed for {Type} {Keyspace} {Prefix}", log.Type, log.Keyspace, log.Prefix);
					}
				}
			}
			return true;
		}
		catch (OperationCanceledException) when (token.IsCancellationRequested)
		{
			return false;
		}
		finally
		{
			string outcome = token.IsCancellationRequested ? "cancelled" : failed == 0 ? "completed" : "partial_failure";
			_logger.LogInformation("DataStore retention sweep {Outcome}: {Collected} logs collected, {Dehydrated} partitions dehydrated, {Failed} failures", outcome, collected, dehydrated, failed);
			_sweep.End(outcome);
		}
	}
}
