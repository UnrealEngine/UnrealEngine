// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation
{
	public readonly record struct LastAccessRecord(NamespaceId Namespace, BucketId Bucket, RefId Key);

	public class LastAccessTrackerReference : LastAccessTracker<LastAccessRecord>
	{
		private readonly LastAccessPolicy _policy;

		public LastAccessTrackerReference(IOptionsMonitor<UnrealCloudDDCSettings> settings, ILogger<LastAccessTrackerReference> logger, LastAccessPolicy policy, Meter meter) : base(settings, logger)
		{
			_policy = policy;
			meter.CreateObservableGauge("last_access.cached_keys", () => CachedKeyCount);
		}

		protected override bool ShouldTrack(LastAccessRecord record) => _policy.ShouldTrack(record.Namespace);

		protected override string BuildCacheKey(LastAccessRecord record)
		{
			return $"{record.Namespace}.{record.Bucket}.{record.Key}";
		}
	}

	public abstract class LastAccessTracker<T> : ILastAccessTracker<T>, ILastAccessCache<T>
	{
		private readonly IOptionsMonitor<UnrealCloudDDCSettings> _settings;
		private readonly ILogger _logger;

		private ConcurrentDictionary<string, LastAccessRecord> _cache = new ConcurrentDictionary<string, LastAccessRecord>();

		// we will exchange the refs dictionary when fetching the records and use a rw lock to make sure no-one is trying to add things at the same time
		private readonly ReaderWriterLock _rwLock = new ReaderWriterLock();

		protected LastAccessTracker(IOptionsMonitor<UnrealCloudDDCSettings> settings, ILogger logger)
		{
			_settings = settings;
			_logger = logger;
		}

		public int CachedKeyCount => Volatile.Read(ref _cache).Count;

		protected abstract string BuildCacheKey(T record);

		protected abstract bool ShouldTrack(T record);

		public bool TryTrackUsed(T record)
		{
			if (!_settings.CurrentValue.EnableLastAccessTracking || !ShouldTrack(record))
			{
				return false;
			}

			long observedTicks = DateTime.UtcNow.Ticks;
			try
			{
				_rwLock.AcquireReaderLock(-1);
				string cacheKey = BuildCacheKey(record);
				if (!_cache.TryGetValue(cacheKey, out LastAccessRecord? cached))
				{
					cached = _cache.GetOrAdd(cacheKey, static (_, state) => new LastAccessRecord(state.Record, state.ObservedTicks), (Record: record, ObservedTicks: observedTicks));
				}
				cached.UpdateLastAccessTime(observedTicks);
				return true;
			}
			finally
			{
				_rwLock.ReleaseLock();
			}
		}

		public async Task<List<(T, DateTime)>> GetLastAccessedRecords()
		{
			return await Task.Run(() =>
			{
				ConcurrentDictionary<string, LastAccessRecord> localReference;
				try
				{
					_rwLock.AcquireWriterLock(-1);
					localReference = _cache;
					_cache = new ConcurrentDictionary<string, LastAccessRecord>();
				}
				finally
				{
					_rwLock.ReleaseWriterLock();
				}

				// The detached dictionary has no writers. Materialize outside the admission lock.
				_logger.LogDebug("Last Access Records collected");
				return localReference.Select(pair => (pair.Value.Record, pair.Value.LastAccessTime)).ToList();
			});
		}

		private class LastAccessRecord
		{
			private long _lastAccessTicks;

			public T Record { get; }
			public DateTime LastAccessTime => new DateTime(Volatile.Read(ref _lastAccessTicks), DateTimeKind.Utc).ToLocalTime();

			public LastAccessRecord(T record, long lastAccessTicks)
			{
				Record = record;
				_lastAccessTicks = lastAccessTicks;
			}

			// Racing touches may overwrite a slightly newer observation; best-effort tracking does not require a local maximum.
			public void UpdateLastAccessTime(long observedTicks) => Interlocked.Exchange(ref _lastAccessTicks, observedTicks);
		}
	}
}
