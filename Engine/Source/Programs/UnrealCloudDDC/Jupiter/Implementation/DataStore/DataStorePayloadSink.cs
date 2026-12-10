// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.DataStore;

/// <summary>A payload is borrowed only until this synchronous call returns; consumers must copy any retained bytes.</summary>
internal delegate void DataStorePayloadConsumer(DataStoreSegmentId segment, DataStorePartitionKey key, ReadOnlySpan<byte> payload);

/// <summary>Appends borrowed bytes and metadata to an exclusively owned bulk-load builder.</summary>
internal delegate void PartitionPayloadConsumer(DataStorePartitionKey key, ReadOnlySpan<byte> payload, long ticks, bool finalized);

/// <summary>Optional direct cold-load path; publishes only after successful replay and construction.</summary>
internal interface IPartitionPayloadStore
{
	Task<long> BulkLoadPayloadsAsync<TObjectType>(Func<PartitionPayloadConsumer, Task> replay, CancellationToken token) where TObjectType : struct, IDataStoreTableObject<TObjectType>;
}

/// <summary>Optional full-hydration capability. Other consumers retain the owned-payload table-log API.</summary>
internal interface IDataStoreHydrationSource
{
	Task ReplayPayloadsAsync(DataStorePayloadSink sink, DataStoreSegmentId? startSegment = null,
		Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, CancellationToken cancellationToken = default);
}

/// <summary>Tracks consumer failures so an exception resembling corrupt input cannot be swallowed by a replay handler.</summary>
internal sealed class DataStorePayloadSink(DataStorePayloadConsumer consume)
{
	public Exception? Failure { get; private set; }

	public void Invoke(DataStoreSegmentId segment, DataStorePartitionKey key, ReadOnlySpan<byte> payload)
	{
		try
		{
			consume(segment, key, payload);
		}
		catch (Exception exception)
		{
			Failure = exception;
			throw;
		}
	}
}
