// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Serialization;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;

namespace Jupiter.DataStore;

public readonly struct DataStorePartitionKey : IEquatable<DataStorePartitionKey>
{
	private static readonly ByteArrayComparer s_comparer = new ByteArrayComparer();
	public byte[] Bytes { get; }

	public DataStorePartitionKey(byte[] key)
	{
		Bytes = key;
	}

	public bool Equals(DataStorePartitionKey other)
	{
		return s_comparer.Equals(Bytes, other.Bytes);
	}

	public override bool Equals(object? obj)
	{
		return obj is DataStorePartitionKey other && Equals(other);
	}

	public override int GetHashCode()
	{
		return s_comparer.GetHashCode(Bytes);
	}

	public override string ToString()
	{
		return StringUtils.FormatAsHexString(Bytes);
	}

	public static bool operator ==(DataStorePartitionKey left, DataStorePartitionKey right)
	{
		return left.Equals(right);
	}

	public static bool operator !=(DataStorePartitionKey left, DataStorePartitionKey right)
	{
		return !(left == right);
	}
}

public record DataStorePartitionValue(byte[] Bytes, bool IsFinalized)
{
	public DataStorePartitionValue(byte[] Bytes, bool isFinalized, DateTime creationTime) : this(Bytes, isFinalized)
	{
		CreationTime = creationTime;
	}

	public DateTime CreationTime { get; init; } = DateTime.UtcNow;
}

internal record DataStorePartitionValueContainer(DataStorePartitionKey Key, byte[] Payload)
{
	public byte[] SerializeToCompactBinary()
	{
		// we serialize as anonymous fields to save a few bytes on tracking information
		CbWriter writer = new CbWriter();
		writer.BeginArray();
		writer.WriteHashValue(new IoHash(Key.Bytes));
		if (Payload.Length != 0)
		{
			writer.WriteObject(new CbObject(Payload));
		}
		else
		{
			writer.WriteNullValue();
		}

		writer.EndArray();

		return writer.ToByteArray();
	}

	public static DataStorePartitionValueContainer? DeserializeFromCompactBinary(byte[] b)
	{
		CbArray o = new CbArray(b);
		CbFieldIterator i = o.CreateIterator();

		if (!i.Current.IsHash())
		{
			return null;
		}
		DataStorePartitionKey key = new DataStorePartitionKey(i.Current.AsHash().ToByteArray());
		if (!i.MoveNext())
		{
			// partial object, failed to find the actual payload field
			return null;
		}

		if (!i.Current.IsObject() && !i.Current.IsNull())
		{
			return null;
		}

		// if the field is a null we keep the empty payload
		byte[] payload = Array.Empty<byte>();
		if (i.Current.IsObject())
		{
			payload = i.Current.AsObject().GetView().ToArray();
		}

		return new DataStorePartitionValueContainer(key, payload);
	}
}
#pragma warning disable CA1001 // TODO: manual reset event is disposable but we do not dispose it 
internal class DataStoreTablePartition<TObjectType> where TObjectType : class
#pragma warning restore CA1001
{
	private readonly ILogger<DataStoreTablePartition<TObjectType>> _logger;
	private readonly KeyspaceId _keyspaceId;
	private readonly TableType _type;
	private readonly string _prefix;
	private readonly Func<KeyspaceId, TObjectType, Task>? _onObjectWritten;
	private readonly ConcurrentDictionary<DataStorePartitionKey, DataStorePartitionValue> _values = new ConcurrentDictionary<DataStorePartitionKey, DataStorePartitionValue>(Environment.ProcessorCount, capacity: 4096);
	private readonly IDataStoreTableLog _tableLog;
	private DataStoreSegmentId? _lastHydratedSegment = null;
	private bool _isHydrated = false;
	private readonly ManualResetEventSlim _hydrationInProgress= new ManualResetEventSlim(false);
	//private readonly Lock _hydrationCheckLock = new Lock();

	public DataStoreTablePartition(IServiceProvider provider, KeyspaceId keyspaceId, TableType type, string prefix, Func<KeyspaceId, TObjectType, Task>? onObjectWritten = null)
	{
		_logger = provider.GetRequiredService<ILogger<DataStoreTablePartition<TObjectType>>>();
		_keyspaceId = keyspaceId;
		_type = type;
		_prefix = prefix;
		_onObjectWritten = onObjectWritten;
		_tableLog = provider.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspaceId, type, prefix);
	}

	public bool IsEmpty => _values.IsEmpty;

	public async Task EnsureHydrationAsync(CancellationToken token)
	{
		// ReSharper disable once InconsistentlySynchronizedField
		if (_isHydrated)
		{
			return;
		}

		if (_hydrationInProgress.IsSet)
		{
			while (_hydrationInProgress.IsSet)
			{
				_hydrationInProgress.Wait(TimeSpan.FromMilliseconds(10), token);
				await Task.Yield();
			}
		}
		else
		{
			_hydrationInProgress.Set();
		}

		if (!_isHydrated)
		{
			try
			{
				await HydratePartitionAsync(token);
			}
			finally
			{
				_isHydrated = true;
				_hydrationInProgress.Reset();
			}
		}
	}

	private async Task RehydratePartitionAsync(CancellationToken token)
	{
		_isHydrated = false;
		_values.Clear();
		_lastHydratedSegment = null;
		await EnsureHydrationAsync(token);
	}

	private async Task HydratePartitionAsync(CancellationToken token)
	{
		try
		{
			await foreach ((DataStoreSegmentId segmentId, byte[] b) in _tableLog.GetEntriesAsync(startSegment: _lastHydratedSegment, cancellationToken: token))
			{
				DataStorePartitionValueContainer? v = DataStorePartitionValueContainer.DeserializeFromCompactBinary(b);
				if (v == null)
				{
					continue;
				}

				DataStorePartitionKey? key = v.Key;
				DateTimeOffset time = segmentId.AsTimeOffset();
				if (v.Payload.Length == 0)
				{
					// tombstone found - this entry was deleted
					_values.TryRemove(key.Value, out _);
				}
				else
				{
					_values.AddOrUpdate(key.Value, new DataStorePartitionValue(v.Payload, isFinalized: true, time.DateTime), (_, _) => new DataStorePartitionValue(v.Payload, isFinalized: true, time.DateTime));
				}

				_lastHydratedSegment = segmentId;
			}

			_isHydrated = true;
		}
		catch (InvalidStreamException e)
		{
			_logger.LogError(e, "Invalid stream when parsing table log {Type} {Keyspace} {Prefix}", _type, _keyspaceId, _prefix);
		}
	}

	/*public async Task PopulatePartitionIndexAsync(CancellationToken token)
	{
		// TODO: Read only the index information and populated that
		await foreach ((CbObjectId generation, byte[] _) in _tableLog.GetEntriesAsync(startGeneration: _lastHydratedIndexGeneration, cancellationToken: token))
		{
			//_indexedRecords.AddOrUpdate(key, record, (_, _) => record);

			_lastHydratedIndexGeneration = generation;
		}
	}*/

	public async Task InsertAsync(DataStorePartitionKey key, TObjectType record, bool isFinalized, CancellationToken cancellationToken)
	{
		await EnsureHydrationAsync(cancellationToken);
		byte[] payload = CbSerializer.SerializeToByteArray(record);
		// only commit to the log if this record is finalized
		if (isFinalized)
		{
			bool writeToLog = true;
			if (_values.TryGetValue(key, out DataStorePartitionValue? value))
			{
				// do not update the log entry if the object is the same, and we have recently written it and it was already finalized
				if (!ShouldRefresh(value.CreationTime) && ByteArrayComparer.Default.Equals(payload, value.Bytes) && value.IsFinalized)
				{
					writeToLog = false;
				}
			}

			if (writeToLog)
			{
				Task? onObjectWrittenTask = _onObjectWritten?.Invoke(_keyspaceId, record);
				DataStorePartitionValueContainer container = new DataStorePartitionValueContainer(key, payload);
				byte[] b = container.SerializeToCompactBinary();
				await _tableLog.InsertAsync(key, b, cancellationToken: cancellationToken);
				if (onObjectWrittenTask != null)
				{
					await onObjectWrittenTask;
				}
			}
		}

		_values.AddOrUpdate(key, new DataStorePartitionValue(payload, isFinalized), (_, _) => new DataStorePartitionValue(payload, isFinalized));
	}

	private static bool ShouldRefresh(DateTime creationTime)
	{
		if (creationTime < DateTime.Now.AddDays(-7))
		{
			// if the record is more then 7 days old we touch it to make sure its kept alive
			return true;
		}

		return false;
	}

	public async Task EnsureRefreshAsync(DataStorePartitionKey key, CancellationToken cancellationToken)
	{
		await EnsureHydrationAsync(cancellationToken);
		if (_values.TryGetValue(key, out DataStorePartitionValue? value))
		{
			TObjectType record = CbSerializer.Deserialize<TObjectType>(value.Bytes);

			await InsertAsync(key, record, isFinalized: true, cancellationToken);
		}
	}

	public async Task<TObjectType?> FindAsync(DataStorePartitionKey key, CancellationToken cancellationToken)
	{
		await EnsureHydrationAsync(cancellationToken);
		if (_values.TryGetValue(key, out DataStorePartitionValue? value))
		{
			// object was requested, refresh it if we last read it a while ago to make sure it stays alive
			bool shouldRefresh = ShouldRefresh(value.CreationTime);
			
			try
			{
				TObjectType record = CbSerializer.Deserialize<TObjectType>(value.Bytes);

				if (shouldRefresh)
				{
					await InsertAsync(key, record, isFinalized: true, cancellationToken);
				}

				return record;
			}
			catch (Exception)
			{
				// invalid object, ignore it
				return null;
			}
		}

		return null;
	}

	public async Task<(TObjectType?, DataStorePartitionValue?)> FindValueAsync(DataStorePartitionKey key, CancellationToken cancellationToken)
	{
		await EnsureHydrationAsync(cancellationToken);
		if (_values.TryGetValue(key, out DataStorePartitionValue? value))
		{
			// object was requested, refresh it if we last read it a while ago to make sure it stays alive
			bool shouldRefresh = ShouldRefresh(value.CreationTime);
			
			try
			{
				TObjectType record = CbSerializer.Deserialize<TObjectType>(value.Bytes);

				if (shouldRefresh)
				{
					await InsertAsync(key, record, isFinalized: true, cancellationToken);
				}

				return (record, value);
			}
			catch (Exception)
			{
				// invalid object, ignore it
				return (null, null);
			}
		}

		return (null, null);
	}

	public async Task DeleteAsync(DataStorePartitionKey key, CancellationToken cancellationToken)
	{
		await EnsureHydrationAsync(cancellationToken);
		DataStorePartitionValueContainer container = new DataStorePartitionValueContainer(key, Array.Empty<byte>());
		byte[] b = container.SerializeToCompactBinary();
		// insert the delete record into the log
		await _tableLog.InsertAsync(key, b, cancellationToken: cancellationToken);

		_values.TryRemove(key, out _);
	}

	public async Task FlushAsync(CancellationToken cancellationToken)
	{
		await _tableLog.FlushAsync(cancellationToken);
	}

	public async IAsyncEnumerable<(DataStorePartitionKey, TObjectType)> EnumerateRecordsAsync([EnumeratorCancellation] CancellationToken cancellationToken)
	{
		await EnsureHydrationAsync(cancellationToken);

		foreach (KeyValuePair<DataStorePartitionKey, DataStorePartitionValue> pair in _values)
		{
			DataStorePartitionValue value = pair.Value;
			DataStorePartitionKey key = pair.Key;

			TObjectType? record = null;
			try
			{
				record = CbSerializer.Deserialize<TObjectType>(value.Bytes);
			}
			catch (Exception)
			{
				// invalid object, ignore it
			}

			if (record != null)
			{
				yield return (key, record);
			}
		}
	}

	public async Task<long> DropPartitionAsync(CancellationToken cancellationToken)
	{
		await _tableLog.DropPartitionAsync(cancellationToken);
		long countOfEntries = _values.Keys.Count;
		_values.Clear();
		return countOfEntries;
	}

	public async Task RunGarbageCollectionAsync(CancellationToken cancellationToken)
	{
		bool gcHappened = await _tableLog.RunGarbageCollectionAsync(cancellationToken);

		if (gcHappened)
		{
			await RehydratePartitionAsync(cancellationToken);
		}
	}
}