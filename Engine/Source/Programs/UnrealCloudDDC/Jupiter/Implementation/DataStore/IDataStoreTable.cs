// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

/// <summary>The acknowledged result of merging one record, rather than completing a source segment.</summary>
public enum DataStoreMergeOutcome
{
	/// <summary>The retained record required no write.</summary>
	NoOp,
	/// <summary>A record was written where neither resident nor recent state existed.</summary>
	Inserted,
	/// <summary>Existing state, including a tombstone, was changed.</summary>
	Updated,
	/// <summary>An older remote API confirmed a write without distinguishing insertion from update.</summary>
	Changed,
}

/// <summary>Record operations, independent of table residency and partition management.</summary>
public interface IDataStoreTable<T> where T : struct, IDataStoreTableObject<T>
{
	/// <summary>Reads a visible record, optionally projecting metadata without loading its payload or skipping lifetime refresh.</summary>
	Task<DataStoreRecordView> FindAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key,
		bool consistentRead = false, bool throwOnIncompleteState = false, bool includePayload = true, bool refresh = true, CancellationToken cancellationToken = default);

	Task InsertAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, T record, bool isFinalized, CancellationToken cancellationToken);
	Task DeleteAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, CancellationToken cancellationToken);

	/// <summary>Refreshes native record lifetime; returns whether a stored record (including a tombstone) is present.</summary>
	Task<bool> EnsureRefreshAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, bool onRequestPath, CancellationToken cancellationToken);

	/// <summary>Merges a typed import without performing an ordinary-use dependency refresh.</summary>
	Task<DataStoreMergeOutcome> MergeAsync(KeyspaceId keyspace, string prefix, DataStorePartitionKey key, T record, CancellationToken cancellationToken);
}
