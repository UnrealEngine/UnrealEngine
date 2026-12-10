// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Numerics;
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
			Mode = mode;
			_enabled = mode != FilesystemUsageTrackingMode.Legacy;
			if (_enabled)
			{
				meter.CreateObservableGauge("filesystem.usage.estimated_bytes", ObserveBytes, "By", "Estimated committed blob bytes; consult coverage for incomplete baselines. Excludes staging and temporary files.");
				meter.CreateObservableGauge("filesystem.usage.coverage", ObserveCoverage, "1", "Fraction of blob hash directories with a measured baseline.");
				meter.CreateObservableGauge("filesystem.usage.scan_churn_bytes", ObserveScanChurn, "By", "Bytes added or removed during the most recent measurement of each leaf; indicates scan uncertainty, not all possible drift.");
				meter.CreateObservableGauge("filesystem.usage.checkpoint_age", ObserveCheckpointAge, "s", "Time since the last saved accounting checkpoint.");
				meter.CreateObservableGauge("filesystem.usage.reconciliation_age", ObserveReconciliationAge, "s", "Time since the last completed namespace sweep or known-empty baseline.");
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

		internal bool Enabled => _enabled;
		internal FilesystemUsageTrackingMode Mode { get; }

		internal IEnumerable<(NamespaceId Namespace, NamespaceAccountingState Usage)> Namespaces
		{
			get
			{
				foreach (KeyValuePair<NamespaceId, NamespaceAccountingState> entry in _namespaces)
				{
					yield return (entry.Key, entry.Value);
				}
			}
		}

		private IEnumerable<Measurement<long>> ObserveScanChurn()
		{
			foreach ((NamespaceId ns, NamespaceAccountingState usage) in Namespaces)
			{
				yield return new Measurement<long>(usage.ScanChurnBytes, new KeyValuePair<string, object?>("namespace", ns.ToString()));
			}
		}

		private IEnumerable<Measurement<double>> ObserveCheckpointAge()
		{
			foreach ((NamespaceId ns, NamespaceAccountingState usage) in Namespaces)
			{
				long ticks = usage.LastCheckpointTicks;
				if (ticks != 0)
				{
					yield return new Measurement<double>(Math.Max(0, (DateTime.UtcNow.Ticks - ticks) / (double)TimeSpan.TicksPerSecond), new KeyValuePair<string, object?>("namespace", ns.ToString()));
				}
			}
		}

		private IEnumerable<Measurement<double>> ObserveReconciliationAge()
		{
			foreach ((NamespaceId ns, NamespaceAccountingState usage) in Namespaces)
			{
				long ticks = usage.GetReport().LastReconciliationTicks;
				if (ticks != 0)
				{
					yield return new Measurement<double>((DateTime.UtcNow.Ticks - ticks) / (double)TimeSpan.TicksPerSecond, new KeyValuePair<string, object?>("namespace", ns.ToString()));
				}
			}
		}

		internal UsageReport GetReport(NamespaceId ns) => _namespaces.TryGetValue(ns, out NamespaceAccountingState? usage) ? usage.GetReport() : default;

		internal readonly record struct UsageReport(long EstimatedBytes, int MeasuredLeaves, long LastReconciliationTicks);

		internal NamespaceAccountingState RegisterNamespace(NamespaceId ns, bool knownEmpty)
		{
			return _namespaces.GetOrAdd(ns, _ => new NamespaceAccountingState(_enabled, knownEmpty));
		}

		internal void RestoreNamespace(NamespaceId ns, FilesystemUsageSnapshot snapshot, long checkpointTicks)
		{
			NamespaceAccountingState usage = RegisterNamespace(ns, knownEmpty: false);
			usage.Restore(snapshot, checkpointTicks);
		}

		internal (long EstimatedBytes, bool HasCompleteBaseline) GetUsage(NamespaceId ns)
		{
			UsageReport report = GetReport(ns);
			return (report.EstimatedBytes, report.MeasuredLeaves == LeafCount);
		}

		/// <summary>In-memory reports only. The store owns measurement, persistence and scheduling.</summary>
		internal sealed class NamespaceAccountingState
		{
			private const int PageSize = FilesystemUsageSnapshot.PageSize;
			private readonly bool _enabled;
			private readonly object _sync = new object();
			private FilesystemLeafUsage[]?[]? _pages;
			private long[]? _measured;
			private long _bytes;
			private long _scanChurnBytes;
			private int _measuredLeaves;
			private int _nextLeaf;
			private int _scanningLeaf = -1;
			private long _activeScanChurn;
			private bool _activeScanUncertain;
			private long _lastCheckpointTicks;
			private long _lastReconciliationTicks;

			private bool _canRestore;

			internal UsageReport GetReport()
			{
				lock (_sync)
				{
					return new UsageReport(_bytes, _measuredLeaves, _lastReconciliationTicks);
				}
			}

			internal long EstimatedBytes
			{
				get
				{
					lock (_sync)
					{
						return _bytes;
					}
				}
			}
			internal long ScanChurnBytes
			{
				get
				{
					lock (_sync)
					{
						return _scanChurnBytes;
					}
				}
			}
			internal long LastCheckpointTicks
			{
				get
				{
					lock (_sync)
					{
						return _lastCheckpointTicks;
					}
				}
			}
			internal double Coverage
			{
				get
				{
					lock (_sync)
					{
						return (double)_measuredLeaves / LeafCount;
					}
				}
			}
			internal int NextLeaf
			{
				get
				{
					lock (_sync)
					{
						return _nextLeaf;
					}
				}
			}
			internal NamespaceAccountingState(bool enabled, bool knownEmpty)
			{
				_enabled = enabled;
				Reset(knownEmpty);
				_canRestore = enabled && !knownEmpty;
			}

			internal void Reset(bool knownEmpty)
			{
				if (!_enabled)
				{
					return;
				}
				lock (_sync)
				{
					_canRestore = false;
					if (knownEmpty)
					{
						_pages = null;
						_bytes = 0;
						_scanChurnBytes = 0;
					}
					_measured = null;
					_measuredLeaves = knownEmpty ? LeafCount : 0;
					_scanningLeaf = -1;
					_nextLeaf = 0;
					_lastReconciliationTicks = knownEmpty ? DateTime.UtcNow.Ticks : 0;
				}
			}

			private ref FilesystemLeafUsage GetLeaf(int leaf)
			{
				_pages ??= new FilesystemLeafUsage[LeafCount / PageSize][];
				FilesystemLeafUsage[] page = _pages[leaf / PageSize] ??= new FilesystemLeafUsage[PageSize];
				return ref page[leaf % PageSize];
			}

			internal void Record(int leaf, long delta)
			{
				if (!_enabled || delta == 0)
				{
					return;
				}
				lock (_sync)
				{
					GetLeaf(leaf).Bytes += delta;
					_bytes += delta;
					if (_scanningLeaf == leaf)
					{
						_activeScanChurn += Math.Abs(delta);
					}
				}
			}

			private void SetMeasured(int leaf, bool measured)
			{
				bool previous = _measured == null ? _measuredLeaves == LeafCount : (_measured[leaf / 64] & (1L << (leaf % 64))) != 0;
				if (previous == measured)
				{
					return;
				}
				if (_measured == null)
				{
					_measured = new long[LeafCount / 64];
					if (_measuredLeaves == LeafCount)
					{
						Array.Fill(_measured, -1L);
					}
				}
				_measured[leaf / 64] ^= 1L << (leaf % 64);
				_measuredLeaves += measured ? 1 : -1;
			}

			internal void MarkUncertain(int leaf)
			{
				if (_enabled)
				{
					lock (_sync)
					{
						_canRestore = false;
						SetMeasured(leaf, false);
						if (_scanningLeaf == leaf)
						{
							_activeScanUncertain = true;
						}
					}
				}
			}

			internal void BeginScan(int leaf)
			{
				lock (_sync)
				{
					if (_scanningLeaf != -1)
					{
						throw new InvalidOperationException("Only one leaf measurement per namespace may run at a time.");
					}
					_canRestore = false;
					_scanningLeaf = leaf;
					_activeScanChurn = 0;
					_activeScanUncertain = false;
				}
			}

			internal void CompleteScan(int leaf, long? measuredBytes)
			{
				lock (_sync)
				{
					if (_scanningLeaf != leaf)
					{
						return; // Namespace deletion reset accounting during enumeration.
					}
					if (measuredBytes.HasValue)
					{
						// A scan is approximate under concurrent mutation. Always make progress;
						// the next pass repairs drift without requiring a quiet directory.
						if (measuredBytes.Value != 0 || _activeScanChurn != 0 || _pages?[leaf / PageSize] != null)
						{
							ref FilesystemLeafUsage state = ref GetLeaf(leaf);
							_bytes += measuredBytes.Value - state.Bytes;
							_scanChurnBytes += _activeScanChurn - state.ScanChurn;
							state.Bytes = measuredBytes.Value;
							state.ScanChurn = _activeScanChurn;
						}
						SetMeasured(leaf, !_activeScanUncertain);
					}
					else
					{
						SetMeasured(leaf, false);
					}
					_scanningLeaf = -1;
				}
			}

			internal void AdvanceCursor(int leaf)
			{
				lock (_sync)
				{
					_nextLeaf = (leaf + 1) % LeafCount;
					if (_nextLeaf == 0)
					{
						_lastReconciliationTicks = DateTime.UtcNow.Ticks;
					}
				}
			}

			internal void CancelScan(int leaf)
			{
				lock (_sync)
				{
					if (_scanningLeaf == leaf)
					{
						_scanningLeaf = -1;
					}
				}
			}

			internal FilesystemUsageSnapshot CreateSnapshot()
			{
				FilesystemUsageSnapshot? snapshot = null;
				try
				{
					snapshot = new FilesystemUsageSnapshot();
					// Copy bounded pages without holding up mutations across the whole namespace.
					for (int page = 0; page < FilesystemUsageSnapshot.PageCount; page++)
					{
						lock (_sync)
						{
							FilesystemLeafUsage[]? source = _pages?[page];
							if (source != null)
							{
								source.AsSpan(0, PageSize).CopyTo(snapshot.RentPage(page));
							}
							for (int word = 0; word < PageSize / 64; word++)
							{
								int index = page * PageSize / 64 + word;
								snapshot.MeasuredLeaves[index] = _measured?[index] ?? (_measuredLeaves == LeafCount ? -1L : 0L);
							}
						}
					}
					lock (_sync)
					{
						snapshot.NextLeaf = _nextLeaf;
						snapshot.LastReconciliationTicks = _lastReconciliationTicks;
					}
					FilesystemUsageSnapshot result = snapshot;
					snapshot = null;
					return result;
				}
				finally
				{
					snapshot?.Dispose();
				}
			}

			internal void CheckpointSaved(long timestamp)
			{
				lock (_sync)
				{
					_lastCheckpointTicks = timestamp;
				}
			}

			internal void Restore(FilesystemUsageSnapshot snapshot, long checkpointTicks)
			{
				lock (_sync)
				{
					if (!_canRestore)
					{
						return;
					}
					(long bytes, long churn) = snapshot.CalculateTotals();
					long restoredBytes = checked(_bytes + bytes);
					long restoredChurn = checked(_scanChurnBytes + churn);
					for (int page = 0; page < FilesystemUsageSnapshot.PageCount; page++)
					{
						FilesystemLeafUsage[]? saved = snapshot.Pages[page];
						FilesystemLeafUsage[]? live = _pages?[page];
						if (saved == null || live == null)
						{
							continue;
						}
						for (int offset = 0; offset < PageSize; offset++)
						{
							_ = checked(live[offset].Bytes + saved[offset].Bytes);
							_ = checked(live[offset].ScanChurn + saved[offset].ScanChurn);
						}
					}
					for (int page = 0; page < FilesystemUsageSnapshot.PageCount; page++)
					{
						FilesystemLeafUsage[]? source = snapshot.Pages[page];
						if (source == null)
						{
							continue;
						}
						for (int offset = 0; offset < PageSize; offset++)
						{
							FilesystemLeafUsage saved = source[offset];
							if (saved.Bytes != 0 || saved.ScanChurn != 0)
							{
								ref FilesystemLeafUsage live = ref GetLeaf(page * PageSize + offset);
								live.Bytes += saved.Bytes;
								live.ScanChurn += saved.ScanChurn;
							}
						}
					}
					_bytes = restoredBytes;
					_scanChurnBytes = restoredChurn;
					_measuredLeaves = 0;
					foreach (long word in snapshot.MeasuredLeaves)
					{
						_measuredLeaves += BitOperations.PopCount((ulong)word);
					}
					_measured = _measuredLeaves is 0 or LeafCount ? null : (long[])snapshot.MeasuredLeaves.Clone();
					_nextLeaf = snapshot.NextLeaf;
					_lastReconciliationTicks = snapshot.LastReconciliationTicks;
					_lastCheckpointTicks = checkpointTicks;
					_canRestore = false;
				}
			}
		}
	}

	internal struct FilesystemLeafUsage
	{
		internal long Bytes;
		internal long ScanChurn;
	}

	internal sealed class FilesystemUsageSnapshot : IDisposable
	{
		internal const int PageSize = 256;
		internal const int PageCount = FilesystemUsageTracker.LeafCount / PageSize;
		private static readonly ArrayPool<FilesystemLeafUsage> s_pagePool = ArrayPool<FilesystemLeafUsage>.Create(PageSize, PageCount);
		internal FilesystemLeafUsage[]?[] Pages { get; } = new FilesystemLeafUsage[PageCount][];
		internal long[] MeasuredLeaves { get; } = new long[FilesystemUsageTracker.LeafCount / 64];
		internal int NextLeaf { get; set; }
		internal long LastReconciliationTicks { get; set; }

		internal FilesystemLeafUsage[] RentPage(int page)
		{
			if (Pages[page] == null)
			{
				FilesystemLeafUsage[] buffer = s_pagePool.Rent(PageSize);
				buffer.AsSpan(0, PageSize).Clear();
				Pages[page] = buffer;
			}
			return Pages[page]!;
		}

		internal (long Bytes, long Churn) CalculateTotals()
		{
			long bytes = 0;
			long churn = 0;
			foreach (FilesystemLeafUsage[]? page in Pages)
			{
				if (page == null)
				{
					continue;
				}
				foreach (FilesystemLeafUsage leaf in page.AsSpan(0, PageSize))
				{
					bytes = checked(bytes + leaf.Bytes);
					churn = checked(churn + leaf.ScanChurn);
				}
			}
			return (bytes, churn);
		}

		public void Dispose()
		{
			for (int page = 0; page < PageCount; page++)
			{
				FilesystemLeafUsage[]? buffer = Pages[page];
				if (buffer != null)
				{
					Pages[page] = null;
					s_pagePool.Return(buffer, clearArray: true);
				}
			}
			GC.SuppressFinalize(this);
		}
	}
}
