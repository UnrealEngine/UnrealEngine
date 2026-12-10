// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Json;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.FunctionalTests.Replication;

public partial class DataStoreReplicationIsolationTests
{
	[TestMethod]
	[DataRow(null, 32)]
	[DataRow(8, 48)]
	public async Task SixOfFiftyJobsUseIdleCapacityOnlyWhenEnabledAsync(int? ceiling, int expected)
	{
		await StartAsync();
		using SourceHandler source = new() { BlockAllInventories = true };
		List<string> namespaces = Enumerable.Range(0, 50).Select(index => "job" + index.ToString("D2", System.Globalization.CultureInfo.InvariantCulture)).ToList();
		NamespaceSettings policies = _host!.Services.GetRequiredService<IOptionsMonitor<NamespaceSettings>>().CurrentValue;
		foreach (string ns in namespaces)
		{
			policies.Policies.Add(ns, new NamespacePolicy { StoragePool = ns });
		}
		using DataStoreReplicator owner = Create(source, budget: 256, tables: new[] { "Ref" }, namespaces: namespaces, ceiling: ceiling);
		DataStoreReplicationJob[] jobs = owner.Jobs.ToArray();
		Assert.HasCount(50, jobs);
		DataStoreReplicationJob[] heavy = jobs.Take(2).Concat(jobs.Skip(6).Take(4)).ToArray();
		Assert.AreEqual(32, heavy.Sum(job => job.Workers));
		try
		{
			Task<bool[]> run = Task.WhenAll(heavy.Select(job => job.StartAsync()));
			await source.AllInventoriesEntered(expected).WaitAsync(s_timeout);
			Assert.AreEqual(expected, source.ActiveInventories);
			foreach (DataStoreReplicationJob job in heavy)
			{
				Assert.AreEqual(ceiling ?? job.Workers, source.Inventories[(job.Keyspace.ToString(), TableType.Ref)]);
			}
			source.Release.TrySetResult();
			await run.WaitAsync(s_timeout);
			Assert.AreEqual(expected, source.MaximumActiveInventories);
		}
		finally
		{
			source.Release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task LendingHandlesOneOrNoEligibleJobAsync(bool eligible)
	{
		await StartAsync();
		using SourceHandler source = new();
		using DataStoreReplicator owner = Create(source, budget: 1, tables: new[] { eligible ? "Ref" : "Blob" }, namespaces: new() { "first" }, ceiling: 8);
		Assert.HasCount(eligible ? 1 : 0, owner.Jobs.ToArray());
		Assert.AreEqual(eligible, await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		Assert.IsFalse(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
	}

	[TestMethod]
	[DataRow(4, 8, false)]
	[DataRow(5, 8, false)]
	[DataRow(64, 8, false)]
	[DataRow(3, 8, true)]
	[DataRow(5, 1, true)]
	public async Task LendingRetainsTotalBoundLargerSharesAndPhysicalCidJobsAsync(int budget, int ceiling, bool shared)
	{
		await StartAsync(sharedPool: shared);
		using SourceHandler source = new() { SharedPool = shared, BlockAllInventories = true };
		using DataStoreReplicator owner = Create(source, budget: budget, ceiling: ceiling);
		DataStoreReplicationJob[] jobs = owner.Jobs.ToArray();
		Assert.HasCount(shared ? 3 : 4, jobs);
		Assert.AreEqual(budget, jobs.Sum(job => job.Workers));
		foreach (DataStoreReplicationJob job in jobs)
		{
			Assert.AreEqual(Math.Max(job.Workers, Math.Min(budget, ceiling)), job.Lanes);
		}
		try
		{
			Task<bool> run = owner.TriggerNewReplicationsAsync();
			await source.AllInventoriesEntered(budget).WaitAsync(s_timeout);
			Assert.AreEqual(budget, source.ActiveInventories);
			source.Release.TrySetResult();
			await run.WaitAsync(s_timeout);
			Assert.AreEqual(budget, source.MaximumActiveInventories);
			Assert.AreEqual(jobs.Length * SourceHandler.Partitions, source.Inventories.Values.Sum());
		}
		finally
		{
			source.Release.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge)]
	[DataRow(DataStoreReplicationMode.Seed)]
	public async Task ReturningJobRunsAtSegmentBoundaryWhileLongPartitionContinuesAsync(DataStoreReplicationMode mode)
	{
		await StartAsync();
		using LendingSource source = new();
		using DataStoreReplicator owner = LendingReplicator(source, mode);
		DataStoreReplicationJob heavy = owner.Jobs.Single(job => job.Namespace == new NamespaceId("first"));
		DataStoreReplicationJob returning = owner.Jobs.Single(job => job.Namespace == new NamespaceId("second"));
		Task<bool> longPass = heavy.StartAsync();
		try
		{
			LendingSource.Download first = await source.NextAsync();
			LendingSource.Download second = await source.NextAsync();
			Assert.AreNotEqual(first.Segment.Prefix, second.Segment.Prefix, "One active import lane per partition.");
			Task<bool> shortPass = returning.StartAsync();
			await source.ReturningDiscovered.Task.WaitAsync(s_timeout);
			// Inventory admission is queued before releasing either borrowed slot.
			Assert.IsTrue(await TestWait.UntilAsync(() => Waiting(returning) == 1, s_timeout));
			first.Release.SetResult();
			LendingSource.Download next = await source.NextAsync();
			if (next.Segment.Keyspace == new KeyspaceId("first"))
			{
				// The returning job used its turn for inventory. Its next turn must precede another heavy segment.
				Assert.AreEqual(first.Segment.Prefix, next.Segment.Prefix);
				Assert.IsTrue(next.Segment.SegmentId.AsTimeOffset() > first.Segment.SegmentId.AsTimeOffset());
				next.Release.SetResult();
				next = await source.NextAsync();
			}
			Assert.AreEqual(new KeyspaceId("second"), next.Segment.Keyspace);
			Assert.IsFalse(longPass.IsCompleted);
			Assert.IsNull(heavy.Owner.State.LastBucket, "Yielding cannot complete the logical traversal.");
			next.Release.SetResult();
			Assert.IsTrue(await shortPass.WaitAsync(s_timeout));
			Assert.IsFalse(longPass.IsCompleted, "The other heavy partition remains blocked.");
			await returning.Owner.FlushCheckpointAsync();
			Assert.IsNotNull(returning.Owner.State.LastBucket);
			source.ReleaseAll.TrySetResult();
			Assert.IsTrue(await longPass.WaitAsync(s_timeout));
			await heavy.Owner.FlushCheckpointAsync();
			Assert.IsNotNull(heavy.Owner.State.LastBucket);
			Assert.AreEqual(5, source.Downloads);
			foreach (IGrouping<(KeyspaceId Keyspace, string Prefix), DataStoreSegmentReplicationLogEvent> partition in source.DownloadHistory.GroupBy(segment => (segment.Keyspace, segment.Prefix)))
			{
				DataStoreSegmentId[] actual = partition.Select(segment => segment.SegmentId).ToArray();
				CollectionAssert.AreEqual(actual.OrderBy(id => id).ToArray(), actual);
				Assert.AreEqual(partition.Key.Keyspace == heavy.Keyspace ? 2 : 1, actual.Length);
			}
			Assert.AreEqual(3, source.Inventories);
			Assert.AreEqual(2, source.MaximumActive);
			Assert.IsFalse(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout), "Yielding must preserve receipts and Seed existence checks.");
			Assert.AreEqual(5, source.Downloads);
		}
		finally
		{
			source.ReleaseAll.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	private static int Waiting(DataStoreReplicationJob job)
	{
		// Observe through metrics rather than reading the scheduler's mutable queues.
		int waiting = 0;
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, observer) =>
		{
			if (instrument.Name == "datastore-replication.capacity.waiting")
			{
				observer.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<int>((_, value, tags, _) =>
		{
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key == "namespace" && Equals(tag.Value, job.Namespace.ToString()))
				{
					waiting += value;
				}
			}
		});
		listener.Start();
		listener.RecordObservableInstruments();
		return waiting;
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CanceledOrFailedBorrowedWorkReturnsCapacityForTheNextPassAsync(bool failure)
	{
		await StartAsync();
		using LendingSource source = new();
		using DataStoreReplicator owner = LendingReplicator(source, DataStoreReplicationMode.Merge);
		DataStoreReplicationJob heavy = owner.Jobs.Single(job => job.Namespace == new NamespaceId("first"));
		Task<bool> pass = heavy.StartAsync();
		try
		{
			LendingSource.Download first = await source.NextAsync();
			LendingSource.Download second = await source.NextAsync();
			Assert.AreEqual(1, heavy.Workers);
			Assert.AreEqual(heavy.Keyspace, first.Segment.Keyspace);
			Assert.AreEqual(heavy.Keyspace, second.Segment.Keyspace);
			if (failure)
			{
				first.Release.SetException(new TimeoutException("Simulated segment timeout."));
				await source.FailureObserved.Task.WaitAsync(s_timeout);
				source.ReleaseAll.TrySetResult();
				await pass.WaitAsync(s_timeout);
			}
			else
			{
				await owner.StopReplicatingAsync().WaitAsync(s_timeout);
				await Assert.ThrowsAsync<OperationCanceledException>(() => pass);
			}
			source.ReleaseAll.TrySetResult();
			Assert.IsTrue(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			Assert.IsFalse(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			Assert.IsTrue(source.MaximumActive <= 2);
		}
		finally
		{
			source.ReleaseAll.TrySetResult();
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	[DataRow(DataStoreReplicationMode.Merge, false, false)]
	[DataRow(DataStoreReplicationMode.Merge, true, false)]
	[DataRow(DataStoreReplicationMode.Seed, false, false)]
	[DataRow(DataStoreReplicationMode.Seed, true, false)]
	[DataRow(DataStoreReplicationMode.Merge, false, true)]
	[DataRow(DataStoreReplicationMode.Merge, true, true)]
	[DataRow(DataStoreReplicationMode.Seed, false, true)]
	[DataRow(DataStoreReplicationMode.Seed, true, true)]
	public async Task StalledBorrowedBodiesReleaseCapacityAndCanRetryAsync(DataStoreReplicationMode mode, bool stallAtEnd, bool cancelPass)
	{
		await StartAsync();
		ConcurrentQueue<StalledSegmentStream> streams = new();
		using LendingSource source = new();
		source.DownloadContent = (_, bytes) =>
		{
			StalledSegmentStream stream = new(bytes, stallAtEnd);
			streams.Enqueue(stream);
			return new StreamContent(stream);
		};
		using DataStoreReplicator owner = LendingReplicator(source, mode, timeout: TimeSpan.FromSeconds(2));
		DataStoreReplicationJob heavy = owner.Jobs.Single(job => job.Namespace == new NamespaceId("first"));
		DataStoreReplicationJob returning = owner.Jobs.Single(job => job.Namespace == new NamespaceId("second"));
		Task<bool> heavyPass = heavy.StartAsync();
		try
		{
			await source.NextAsync();
			await source.NextAsync();
			Assert.IsTrue(await TestWait.UntilAsync(() => streams.Count == 2, s_timeout));
			await Task.WhenAll(streams.Select(stream => stream.Entered.Task)).WaitAsync(s_timeout);
			Assert.AreEqual(1, heavy.Workers);
			source.DownloadContent = (_, bytes) => new ByteArrayContent(bytes);
			Task<bool> returningPass = returning.StartAsync();
			Assert.IsTrue(await TestWait.UntilAsync(() => Waiting(returning) == 1, s_timeout));
			if (cancelPass)
			{
				await owner.StopReplicatingAsync().WaitAsync(s_timeout);
				await Assert.ThrowsAsync<OperationCanceledException>(() => heavyPass);
				await Assert.ThrowsAsync<OperationCanceledException>(() => returningPass);
			}
			else
			{
				Assert.IsTrue(await returningPass.WaitAsync(s_timeout), "Body deadlines must return borrowed capacity to the waiting job.");
				Assert.IsFalse(await heavyPass.WaitAsync(s_timeout), "A timed-out segment remains incomplete for retry.");
			}
			Assert.IsTrue(streams.All(stream => stream.Disposed));
			Assert.IsTrue(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			Assert.IsFalse(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		}
		finally
		{
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	[TestMethod]
	public async Task RetainedInventoriesStayBoundedThroughoutSegmentProcessingAsync()
	{
		await StartAsync();
		List<string> namespaces = new() { "first", "second", "third", "fourth" };
		NamespaceSettings policies = _host!.Services.GetRequiredService<IOptionsMonitor<NamespaceSettings>>().CurrentValue;
		foreach (string ns in namespaces)
		{
			policies.Policies[ns] = new NamespacePolicy { StoragePool = ns };
		}
		using LendingSource source = new() { PartitionsPerJob = 8, DownloadContent = (_, bytes) => new ByteArrayContent(bytes) };
		int maximum = 0;
		int sample = 0;
		object observationsLock = new();
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, observer) =>
		{
			if (instrument.Name is "datastore-replication.inventories.active" or "datastore-replication.inventories.wait.duration")
			{
				observer.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<int>((_, value, _, _) => sample += value);
		listener.SetMeasurementEventCallback<double>((_, _, _, _) =>
		{
			lock (observationsLock)
			{
				sample = 0;
				listener.RecordObservableInstruments();
				maximum = Math.Max(maximum, sample);
			}
		});
		listener.Start();
		const int Budget = 4;
		using DataStoreReplicator owner = LendingReplicator(source, DataStoreReplicationMode.Merge, budget: Budget, namespaces: namespaces);
		try
		{
			Assert.IsTrue(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
			Assert.AreEqual(32, source.Inventories);
			Assert.IsTrue(maximum > 0 && maximum <= 2 * Budget, $"Observed {maximum} retained inventories.");
			Assert.IsFalse(await owner.TriggerNewReplicationsAsync().WaitAsync(s_timeout));
		}
		finally
		{
			await owner.StopReplicatingAsync().WaitAsync(s_timeout);
		}
	}

	private sealed class StalledSegmentStream : MemoryStream
	{
		private readonly bool _stallAtEnd;
		internal TaskCompletionSource Entered { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal bool Disposed { get; private set; }
		internal StalledSegmentStream(byte[] bytes, bool stallAtEnd) : base(bytes) => _stallAtEnd = stallAtEnd;
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			if (!_stallAtEnd || Position == Length)
			{
				Entered.TrySetResult();
				await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
			}
			return await base.ReadAsync(buffer, cancellationToken);
		}
		protected override void Dispose(bool disposing)
		{
			Disposed = true;
			base.Dispose(disposing);
		}
	}

	private DataStoreReplicator LendingReplicator(LendingSource source, DataStoreReplicationMode mode, TimeSpan? timeout = null, int budget = 2, List<string>? namespaces = null)
		=> ActivatorUtilities.CreateInstance<DataStoreReplicator>(_host!.Services, new ReplicatorSettings
		{
			Version = ReplicatorVersion.DataStore, ReplicatorName = "lending", ConnectionString = "http://source/",
			NamespacesToReplicate = namespaces ?? new() { "first", "second" }, DataStoreTableTypes = new[] { "Ref" },
			MaxParallelReplications = budget, DataStoreMaxParallelReplicationsPerJob = budget, DataStoreReplicationMode = mode,
		}, new ClusterSettings(), new ClientFactory(source) { Timeout = timeout ?? TimeSpan.FromSeconds(100) });

	private sealed class LendingSource : HttpMessageHandler
	{
		private readonly Channel<Download> _entered = Channel.CreateUnbounded<Download>();
		private readonly byte[] _bytes = SegmentBytes(TableType.Ref, 1);
		private readonly uint _timestamp = (uint)(DateTimeOffset.UtcNow.ToUnixTimeSeconds() - 1_609_459_200 - 10);
		private int _active;
		internal int MaximumActive { get; private set; }
		internal ConcurrentQueue<DataStoreSegmentReplicationLogEvent> DownloadHistory { get; } = new();
		internal Func<DataStoreSegmentReplicationLogEvent, byte[], HttpContent>? DownloadContent { get; set; }
		internal int? PartitionsPerJob { get; init; }
		internal int Downloads;
		internal int Inventories;
		internal TaskCompletionSource ReturningDiscovered { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal TaskCompletionSource FailureObserved { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal TaskCompletionSource ReleaseAll { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal async Task<Download> NextAsync() => await _entered.Reader.ReadAsync().AsTask().WaitAsync(s_timeout);

		protected override async Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
		{
			string[] path = request.RequestUri!.AbsolutePath.Split('/', StringSplitOptions.RemoveEmptyEntries);
			if (path[^1] == "prefixes")
			{
				string ns = request.RequestUri.Query.Split('=')[1];
				if (ns == "second")
				{
					ReturningDiscovered.TrySetResult();
				}
				return Json(new DataStoreReplicationPartitions(Enumerable.Range(0, PartitionsPerJob ?? (ns == "first" ? 2 : 1))
					.Select(index => new DataStoreReplicationPartition(new KeyspaceId(ns), index.ToString("x2", System.Globalization.CultureInfo.InvariantCulture))).ToList()));
			}
			if (path[^1] == "segments")
			{
				Interlocked.Increment(ref Inventories);
				// Reverse the inventory so ordering is exercised across the yielding boundary.
				return Json(new DataStoreSegmentReplicationLogEvents(Enumerable.Range(0, path[5] == "first" ? 2 : 1).Reverse()
					.Select(index => new DataStoreSegmentReplicationLogEvent(new KeyspaceId(path[5]), TableType.Ref, path[6], new DataStoreSegmentId(0, _timestamp + (uint)index, 0, 0), _bytes.Length)).ToList()));
			}
			DataStoreSegmentReplicationLogEvent segment = new(new KeyspaceId(path[5]), TableType.Ref, path[6], DataStoreSegmentId.Parse(path[^1]), _bytes.Length);
			Download download = new(segment, new(TaskCreationOptions.RunContinuationsAsynchronously));
			int active = Interlocked.Increment(ref _active);
			lock (_entered)
			{
				MaximumActive = Math.Max(MaximumActive, active);
			}
			Interlocked.Increment(ref Downloads);
			try
			{
				DownloadHistory.Enqueue(segment);
				await _entered.Writer.WriteAsync(download, cancellationToken);
				if (DownloadContent != null)
				{
					return new HttpResponseMessage(HttpStatusCode.OK) { Content = DownloadContent(segment, _bytes) };
				}
				Task completed = await Task.WhenAny(download.Release.Task, ReleaseAll.Task).WaitAsync(cancellationToken);
				await completed;
				return new HttpResponseMessage(HttpStatusCode.OK) { Content = new ByteArrayContent(_bytes) };
			}
			catch (TimeoutException)
			{
				FailureObserved.TrySetResult();
				throw;
			}
			finally
			{
				Interlocked.Decrement(ref _active);
			}
		}

		private static HttpResponseMessage Json<T>(T value) => new(HttpStatusCode.OK) { Content = JsonContent.Create(value) };
		internal sealed record Download(DataStoreSegmentReplicationLogEvent Segment, TaskCompletionSource Release);
	}
}
