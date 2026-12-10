// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation;

internal readonly record struct ReplicationStateKey(NamespaceId Namespace, string Name, ReplicatorVersion Version, string Source)
{
	internal DataStorePartitionKey Key => DataStoreImportReceipt.CreateKey("checkpoint", Source, Namespace.ToString(), Version.ToString(), Name);
	internal string Prefix => DataStoreImportReceipt.CheckpointPrefix + Key;
}

/// <summary>Persists DataStore migration replicators' checkpoints independently of their event-log backend.</summary>
public sealed class ReplicatorStateStore : IDisposable
{
	private readonly IServiceProvider _provider;
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly IOptionsMonitor<UnrealCloudDDCSettings> _globalSettings;
	private readonly DataStoreMutationLock _locks = new();

	public ReplicatorStateStore(IServiceProvider provider, IOptionsMonitor<DataStoreSettings> settings, IOptionsMonitor<UnrealCloudDDCSettings> globalSettings)
	{
		_provider = provider;
		_settings = settings;
		_globalSettings = globalSettings;
	}

	private bool UsesDataStore(ReplicationStateKey key) => key.Version == ReplicatorVersion.DataStore ||
		(key.Version == ReplicatorVersion.Blobs && _settings.CurrentValue.Enabled && _settings.CurrentValue.BlobReplicationCheckpointsEnabled);
	private IReplicationLog Legacy => _provider.GetRequiredService<IReplicationLog>();
	private DataStoreTable<DataStoreImportReceipt> Receipts => _provider.GetRequiredService<IDataStoreTableService>().GetLocalTableByType<DataStoreImportReceipt>();

	internal async Task<ReplicatorState?> ReadAsync(ReplicationStateKey key, CancellationToken token = default)
	{
		using IDisposable lease = await _locks.AcquireAsync(key.Key, token);
		if (!UsesDataStore(key))
		{
			return await Legacy.GetReplicatorStateAsync(key.Namespace, key.Name);
		}
		ReplicatorState? state = await ReadCheckpointAsync(key, token);
		if (state != null)
		{
			return state;
		}
		// Resolve the legacy backend only on first use while it is configured. A persisted null cursor is
		// an explicit initialized/reset state, so it must not resurrect an earlier Scylla checkpoint.
		if (_globalSettings.CurrentValue.ReplicationLogWriterImplementation == UnrealCloudDDCSettings.ReplicationLogWriterImplementations.Scylla)
		{
			state = await Legacy.GetReplicatorStateAsync(key.Namespace, key.Name);
		}
		state = new ReplicatorState { LastBucket = state?.LastBucket };
		await WriteCheckpointAsync(key, state.LastBucket, token);
		return state;
	}

	internal async Task<bool> WriteAsync(ReplicationStateKey key, string? lastBucket, ReplicatorState? expectedOldState = null, CancellationToken token = default)
	{
		using IDisposable lease = await _locks.AcquireAsync(key.Key, token);
		bool datastore = UsesDataStore(key);
		if (expectedOldState != null)
		{
			ReplicatorState? current = datastore ? await ReadCheckpointAsync(key, token) : await Legacy.GetReplicatorStateAsync(key.Namespace, key.Name);
			if (current != null && current.LastBucket != expectedOldState.LastBucket)
			{
				return false;
			}
		}
		if (datastore)
		{
			await WriteCheckpointAsync(key, lastBucket, token);
		}
		else
		{
			await Legacy.UpdateReplicatorStateAsync(key.Namespace, key.Name, new ReplicatorState { LastBucket = lastBucket });
		}
		return true;
	}

	private async Task<ReplicatorState?> ReadCheckpointAsync(ReplicationStateKey key, CancellationToken token)
	{
		DataStorePartitionValue? value = await Receipts.ReadWithoutRefreshAsync(KeyspaceId.FromNamespace(key.Namespace), key.Prefix, key.Key, token);
		if (!value.HasValue || value.Value.IsDeleted())
		{
			return null;
		}
		DataStoreImportReceipt.Deserialize(value.Value.GetFirstRow(), out DataStoreImportReceipt receipt);
		if (!receipt.IsCheckpoint)
		{
			throw new InvalidDataException("Expected a replication checkpoint, found a segment completion receipt.");
		}
		return new ReplicatorState { LastBucket = receipt.LastBucket };
	}

	private Task WriteCheckpointAsync(ReplicationStateKey key, string? lastBucket, CancellationToken token)
		// A distinct write token prevents stale resident-value suppression from discarding a rewind that
		// happens to match local bytes while another pod has published a different recent checkpoint.
		=> Receipts.InsertAsync(KeyspaceId.FromNamespace(key.Namespace), key.Prefix, key.Key,
			new DataStoreImportReceipt { IsCheckpoint = true, LastBucket = lastBucket, WriteId = Guid.NewGuid() }, true, token);

	public void Dispose() => _locks.Dispose();
}
