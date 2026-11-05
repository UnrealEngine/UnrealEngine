// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Threading;
using Jupiter.Common;
using Microsoft.Extensions.Options;

namespace Jupiter.Implementation
{
	/// <summary>
	/// Reports committed blob usage from baselines and mutation outcomes supplied by the
	/// filesystem store. This tracker does not access the filesystem or coordinate file operations.
	/// </summary>
	public sealed class FilesystemUsageTracker
	{
		internal const int LeafCount = 65536;
		private readonly ConcurrentDictionary<NamespaceId, NamespaceAccountingState> _namespaces = new ConcurrentDictionary<NamespaceId, NamespaceAccountingState>();
		private readonly bool _enabled;

		public FilesystemUsageTracker(IOptionsMonitor<FilesystemSettings> settings, Meter meter)
		{
			FilesystemUsageTrackingMode mode = settings.CurrentValue.UsageTracking.Mode;
			if (!Enum.IsDefined(mode))
			{
				throw new ArgumentOutOfRangeException(nameof(settings), mode, "Unsupported filesystem usage tracking mode");
			}
			_enabled = mode == FilesystemUsageTrackingMode.Observe;
			if (_enabled)
			{
				meter.CreateObservableGauge("filesystem.usage.estimated_bytes", ObserveBytes, "By", "Estimated committed blob bytes; consult coverage for incomplete baselines. Excludes staging and temporary files.");
				meter.CreateObservableGauge("filesystem.usage.coverage", ObserveCoverage, "1", "Fraction of blob hash directories with a known baseline; zero means existing contents are unmeasured.");
			}
		}

		private IEnumerable<Measurement<long>> ObserveBytes()
		{
			foreach ((NamespaceId ns, NamespaceAccountingState usage) in _namespaces)
			{
				yield return new Measurement<long>(Math.Max(0, usage.EstimatedBytes), new KeyValuePair<string, object?>("namespace", ns.ToString()));
			}
		}

		private IEnumerable<Measurement<double>> ObserveCoverage()
		{
			foreach ((NamespaceId ns, NamespaceAccountingState usage) in _namespaces)
			{
				yield return new Measurement<double>(usage.Coverage, new KeyValuePair<string, object?>("namespace", ns.ToString()));
			}
		}

		/// <summary>The store supplies the initial baseline before making its first namespace mutation.</summary>
		internal NamespaceAccountingState RegisterNamespace(NamespaceId ns, bool knownEmpty)
		{
			return _namespaces.GetOrAdd(ns, _ => new NamespaceAccountingState(_enabled, knownEmpty));
		}

		internal (long EstimatedBytes, bool HasCompleteBaseline) GetUsage(NamespaceId ns)
		{
			return _namespaces.TryGetValue(ns, out NamespaceAccountingState? usage)
				? (usage.EstimatedBytes, usage.Coverage == 1)
				: (0, false);
		}

		/// <summary>
		/// Logical accounting state. The store serializes reports for each leaf and excludes
		/// all leaf reports during a namespace reset. Observable metrics read approximate snapshots.
		/// </summary>
		internal sealed class NamespaceAccountingState
		{
			private readonly bool _enabled;
			private long[]? _unmeasured;
			private long _bytes;
			private int _measuredLeaves;

			internal long EstimatedBytes => Interlocked.Read(ref _bytes);
			internal double Coverage => (double)Volatile.Read(ref _measuredLeaves) / LeafCount;

			internal NamespaceAccountingState(bool enabled, bool knownEmpty)
			{
				_enabled = enabled;
				Reset(knownEmpty);
			}

			internal void Reset(bool knownEmpty)
			{
				if (_enabled)
				{
					if (knownEmpty)
					{
						Interlocked.Exchange(ref _bytes, 0);
					}
					_unmeasured = null;
					Volatile.Write(ref _measuredLeaves, knownEmpty ? LeafCount : 0);
				}
			}

			internal void Record(long delta)
			{
				if (_enabled)
				{
					// Retain signed deltas; clamping loses pre-baseline deletes.
					Interlocked.Add(ref _bytes, delta);
				}
			}

			internal void MarkUncertain(int leaf)
			{
				if (Volatile.Read(ref _measuredLeaves) == 0)
				{
					return;
				}
				long[] unmeasured = LazyInitializer.EnsureInitialized(ref _unmeasured, () => new long[LeafCount / 64]);
				long mask = 1L << (leaf % 64);
				long previous = Interlocked.Or(ref unmeasured[leaf / 64], mask);
				if ((previous & mask) == 0)
				{
					Interlocked.Decrement(ref _measuredLeaves);
				}
			}
		}
	}
}
