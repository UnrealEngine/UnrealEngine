// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	// The listener observes process-wide instruments, including emissions from other test classes.
	[DoNotParallelize]
	[TestClass]
	public class DataStoreLatencyMetricsTests
	{
		private static readonly TimeSpan Timeout = TimeSpan.FromSeconds(10);
		private static TaskCompletionSource Signal() => new(TaskCreationOptions.RunContinuationsAsynchronously);

		[TestMethod]
		[DataRow(0)]
		[DataRow(1)]
		[DataRow(2)]
		public async Task LogInsertCompletesBeforeRequiredDependenciesAsync(int missingKind)
		{
			using Probe probe = new();
			using Fixture fixture = new();
			TaskCompletionSource entered = Signal(), release = Signal();
			BlobId blob = new(new byte[20]);
			async IAsyncEnumerable<ReferenceResolutionItem> ResolveAsync()
			{
				entered.SetResult();
				await release.Task.WaitAsync(Timeout);
				// Count the full traversal, including repeated references.
				yield return ReferenceResolutionItem.Found(blob);
				yield return ReferenceResolutionItem.Found(blob);
				yield return ReferenceResolutionItem.Found(blob);
				if (missingKind == 1)
				{
					yield return ReferenceResolutionItem.Missing(blob);
				}
				else if (missingKind == 2)
				{
					yield return ReferenceResolutionItem.TraversalMissing(blob);
				}
			}
			fixture.Resolver.Setup(x => x.ResolveReferencesAsync(It.IsAny<NamespaceId>(), It.IsAny<CbObject>(), default)).Returns(ResolveAsync);
			CbWriter writer = new();
			writer.BeginObject();
			writer.EndObject();
			byte[] payload = writer.ToByteArray();
			DataStoreTableService tables = new(fixture.Provider);
			Task insert = tables.GetTableByType<DataStoreRefRecord>().InsertAsync(new KeyspaceId("latency-tests"), "test-bucket", new DataStorePartitionKey(new byte[20]), new DataStoreRefRecord(blob, payload), true, default);
			try
			{
				await entered.Task.WaitAsync(Timeout);
				Assert.AreEqual(1, probe.Operations("datastore.update_log").Length);
				Assert.AreEqual(0, probe.Operations("datastore.process_dependencies").Length);
				Assert.IsFalse(insert.IsCompleted, "the request must still await all required dependency processing");
			}
			finally
			{
				release.TrySetResult();
				await insert.WaitAsync(Timeout);
			}
			Assert.AreEqual(1, probe.Operations("datastore.process_dependencies").Length);
			Activity dependencies = probe.Activities.Single(a => a.OperationName == "datastore.process_dependencies");
			Assert.AreEqual("test-bucket", dependencies.GetTagItem("prefix"));
			Assert.AreEqual((long)payload.Length, Convert.ToInt64(dependencies.GetTagItem("payload_bytes")));
			Assert.AreEqual(3L, Convert.ToInt64(dependencies.GetTagItem("referenced_blob_count")));
			Assert.AreEqual(missingKind == 2 ? "partial" : "success", dependencies.GetTagItem("outcome"));
			Assert.IsTrue(probe.Operations("datastore.update_log").All(m => m.Tags.Keys.SequenceEqual(new[] { "datastore.operation" })), "namespace, prefix and work counts must not become operation metric tags");
		}

		[TestMethod]
		public async Task FailedLogInsertIsTimedAndDoesNotRunCallbackAsync()
		{
			using Probe probe = new();
			using Fixture fixture = new();
			fixture.Log.Append = _ => Task.FromException(new InvalidOperationException("append failed"));
			bool callbackRan = false;
			using DataStoreTablePartition<DataStoreBlobRecord> partition = fixture.CreatePartition((_, _, _, _) =>
			{
				callbackRan = true;
				return Task.CompletedTask;
			});
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => partition.InsertAsync(new DataStorePartitionKey(new byte[20]), new DataStoreBlobRecord(new ContentId(new byte[20]), 1, 1), true, default));
			Assert.IsFalse(callbackRan);
			Assert.AreEqual(1, probe.Operations("datastore.update_log").Length);
			Assert.AreEqual("error", probe.Activities.Single(a => a.OperationName == "datastore.update_log").GetTagItem("outcome"));
		}

		[TestMethod]
		public async Task ConcurrentCallersHaveExactlyOneInitiatorAsync()
		{
			using Probe probe = new();
			using Fixture fixture = new();
			using ManualResetEventSlim releaseFactory = new();
			TaskCompletionSource entered = Signal(), releaseHydration = Signal();
			fixture.Log.Read = () =>
			{
				entered.SetResult();
				// Keep Lazy's synchronous factory active while the second caller reaches the gate.
				Assert.IsTrue(releaseFactory.Wait(Timeout));
				return releaseHydration.Task;
			};
			using DataStoreTablePartition<DataStoreBlobRecord> partition = fixture.CreatePartition();
			Task<bool> first = Task.Run(() => partition.EnsureHydrationAsync(default));
			await entered.Task.WaitAsync(Timeout);
			Task<bool> second = Task.Run(() => partition.EnsureHydrationAsync(default));
			try
			{
				Assert.IsTrue(SpinWait.SpinUntil(() => probe.ColdEncounters == 2, Timeout));
				await Task.Delay(150);
			}
			finally
			{
				releaseFactory.Set();
				releaseHydration.TrySetResult();
			}
			bool[] results = await Task.WhenAll(first, second).WaitAsync(Timeout);
			Assert.AreEqual(1, results.Count(x => x));
			Assert.AreEqual(1, fixture.Log.ReadCount);
			Assert.AreEqual(1, probe.Waits.Count(m => m.Tags["datastore.hydration.role"]?.ToString() == "initiator"));
			Assert.AreEqual(1, probe.Waits.Count(m => m.Tags["datastore.hydration.role"]?.ToString() == "joiner"));
			Assert.IsTrue(probe.Waits.All(m => m.Value > 100), "wait durations must include synchronous factory contention");
			Assert.AreEqual(2, probe.SlowWaits.Length, "each caller blocked longer than 100 ms must count once");
			Assert.AreEqual(1, probe.SlowWaits.Count(m => m.Tags["datastore.hydration.role"]?.ToString() == "initiator"));
			Assert.AreEqual(1, probe.SlowWaits.Count(m => m.Tags["datastore.hydration.role"]?.ToString() == "joiner"));
		}

		[TestMethod]
		[DataRow(true)]
		[DataRow(false)]
		public async Task CancellationRecordsOnlyThatCallersWaitAsync(bool cancelInitiator)
		{
			using Probe probe = new();
			using Fixture fixture = new();
			TaskCompletionSource release = Signal();
			fixture.Log.Read = () => release.Task;
			using DataStoreTablePartition<DataStoreBlobRecord> partition = fixture.CreatePartition();
			using CancellationTokenSource cancel = new();
			Task<bool> first = partition.EnsureHydrationAsync(cancelInitiator ? cancel.Token : default);
			Task<bool> second = partition.EnsureHydrationAsync(cancelInitiator ? default : cancel.Token);
			try
			{
				await Task.Delay(150);
				await cancel.CancelAsync();
				await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => cancelInitiator ? first : second);
				Assert.AreEqual(1, probe.Waits.Length);
				Assert.AreEqual("canceled", probe.Waits[0].Tags["datastore.hydration.outcome"]);
				Assert.AreEqual(cancelInitiator ? "initiator" : "joiner", probe.Waits[0].Tags["datastore.hydration.role"]);
				Assert.AreEqual(1, probe.SlowWaits.Length);
				Assert.AreEqual("canceled", probe.SlowWaits[0].Tags["datastore.hydration.outcome"]);
				Assert.IsFalse((cancelInitiator ? second : first).IsCompleted);
			}
			finally
			{
				release.TrySetResult();
				await (cancelInitiator ? second : first).WaitAsync(Timeout);
			}
			Assert.AreEqual(2, probe.Waits.Length);
			Assert.AreEqual(2, probe.SlowWaits.Length);
			Assert.AreEqual(1, fixture.Log.ReadCount);
			Assert.IsTrue(partition.IsHydrated);
		}

		[TestMethod]
		public async Task BackgroundHydrationAndWarmReadsDoNotCountAsRequestWaitsAsync()
		{
			using Probe probe = new();
			using Fixture fixture = new();
			TaskCompletionSource release = Signal();
			fixture.Log.Read = () => release.Task;
			using DataStoreTablePartition<DataStoreBlobRecord> partition = fixture.CreatePartition();
			Task<bool> background = partition.EnsureHydrationAsync(default, onRequestPath: false);
			Task<bool> request = partition.EnsureHydrationAsync(default);
			await Task.Delay(150);
			release.SetResult();
			await Task.WhenAll(background, request).WaitAsync(Timeout);
			await partition.EnsureHydrationAsync(default);
			Assert.AreEqual(1L, probe.ColdEncounters);
			Assert.AreEqual(1, probe.Waits.Length);
			Assert.AreEqual("joiner", probe.Waits[0].Tags["datastore.hydration.role"]);
			CollectionAssert.AreEquivalent(new[] { "datastore.table_type", "datastore.keyspace", "datastore.hydration.role", "datastore.hydration.outcome" }, probe.Waits[0].Tags.Keys.ToArray());
			Assert.AreEqual(1, probe.SlowWaits.Length, "background hydration and warm reads must not increment slow request waits");
			Assert.AreEqual(1.0, probe.SlowWaits[0].Value);
			CollectionAssert.AreEquivalent(probe.Waits[0].Tags.ToArray(), probe.SlowWaits[0].Tags.ToArray());
		}

		[TestMethod]
		[DataRow(0)]
		[DataRow(150)]
		public async Task HydrationCountsAsColdEncounterAndClassifiesRecordedWaitAsync(int hydrationDelayMs)
		{
			using Probe probe = new();
			using Fixture fixture = new();
			fixture.Log.Read = () => Task.Delay(hydrationDelayMs);
			using DataStoreTablePartition<DataStoreBlobRecord> partition = fixture.CreatePartition();
			Assert.IsTrue(await partition.EnsureHydrationAsync(default));
			Assert.AreEqual(1, probe.Waits.Length);
			Assert.AreEqual(1L, probe.ColdEncounters);
			Assert.AreEqual(probe.Waits[0].Value > 100 ? 1 : 0, probe.SlowWaits.Length,
				"slow waits must match the recorded duration even when the test host stalls");
		}

		[TestMethod]
		public async Task FailedHydrationRecordsErrorAndNextCallerRetriesAsync()
		{
			using Probe probe = new();
			using Fixture fixture = new();
			fixture.Log.Read = async () =>
			{
				await Task.Delay(150);
				throw new InvalidOperationException("replay failed");
			};
			using DataStoreTablePartition<DataStoreBlobRecord> partition = fixture.CreatePartition();
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => partition.EnsureHydrationAsync(default));
			Assert.AreEqual(1, probe.SlowWaits.Length);
			Assert.AreEqual("error", probe.SlowWaits[0].Tags["datastore.hydration.outcome"]);
			fixture.Log.Read = () => Task.CompletedTask;
			Assert.IsTrue(await partition.EnsureHydrationAsync(default));
			Assert.AreEqual(2, fixture.Log.ReadCount);
			CollectionAssert.AreEquivalent(new[] { "error", "success" }, probe.Waits.Select(m => m.Tags["datastore.hydration.outcome"]).ToArray());
			Assert.IsTrue(probe.Waits.All(m => m.Tags["datastore.hydration.role"]?.ToString() == "initiator"));
		}

		private sealed record Measurement(string Name, double Value, Dictionary<string, object?> Tags);

		private sealed class Probe : IDisposable
		{
			private readonly MeterListener _listener = new();
			private readonly ActivityListener _activities = new();
			private readonly ConcurrentQueue<Measurement> _measurements = new();
			public ConcurrentQueue<Activity> Activities { get; } = new();
			private long _coldEncounters;
			public long ColdEncounters => Interlocked.Read(ref _coldEncounters);
			public Measurement[] Waits => _measurements.Where(m => m.Name == "datastore.partition.hydration.wait.duration").ToArray();
			public Measurement[] SlowWaits => _measurements.Where(m => m.Name == "datastore.partition.hydration.slow_waits").ToArray();
			public Measurement[] Operations(string operation) => _measurements.Where(m => m.Name == "datastore.operation.duration" && m.Tags["datastore.operation"]?.ToString() == operation).ToArray();

			public Probe()
			{
				_listener.InstrumentPublished = (instrument, listener) =>
				{
					if (instrument.Meter.Name == DataStoreTelemetry.Name)
					{
						listener.EnableMeasurementEvents(instrument);
					}
				};
				_listener.SetMeasurementEventCallback<double>((instrument, value, tags, _) => _measurements.Enqueue(new(instrument.Name, value, tags.ToArray().ToDictionary(t => t.Key, t => t.Value))));
				_listener.SetMeasurementEventCallback<long>((instrument, value, tags, _) =>
				{
					if (instrument.Name == "datastore.partition.hydration.waits")
					{
						Interlocked.Add(ref _coldEncounters, value);
					}
					if (instrument.Name == "datastore.partition.hydration.slow_waits")
					{
						_measurements.Enqueue(new(instrument.Name, value, tags.ToArray().ToDictionary(t => t.Key, t => t.Value)));
					}
				});
				_listener.Start();
				_activities.ShouldListenTo = source => source.Name == DataStoreTelemetry.Name;
				_activities.Sample = (ref ActivityCreationOptions<ActivityContext> _) => ActivitySamplingResult.AllDataAndRecorded;
				_activities.ActivityStopped = Activities.Enqueue;
				ActivitySource.AddActivityListener(_activities);
			}
			public void Dispose()
			{
				_listener.Dispose();
				_activities.Dispose();
			}
		}

		private sealed class Fixture : IDisposable
		{
			public ServiceProvider Provider { get; }
			public RecordingLog Log { get; } = new();
			public Mock<IReferenceResolver> Resolver { get; } = new();

			public Fixture()
			{
				Mock<IOptionsMonitor<DataStoreSettings>> settings = new();
				settings.SetupGet(x => x.CurrentValue).Returns(new DataStoreSettings { CompactPartitionsEnabled = false });
				Mock<IDataStoreTableLogService> logs = new();
				logs.Setup(x => x.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>())).Returns(Log);
				ServiceCollection services = new();
				services.AddLogging();
				services.AddSingleton(settings.Object);
				services.AddSingleton(logs.Object);
				services.AddSingleton(Resolver.Object);
				services.AddSingleton(Mock.Of<INamespacePolicyResolver>(r => r.GetPoliciesForNs(It.IsAny<NamespaceId>()) == new NamespacePolicy()));
				services.AddSingleton(TracerProvider.Default.GetTracer("latency-tests"));
				Provider = services.BuildServiceProvider();
			}
			public DataStoreTablePartition<DataStoreBlobRecord> CreatePartition(Func<KeyspaceId, string, DataStoreBlobRecord, CancellationToken, Task>? callback = null) => new(Provider, new KeyspaceId("latency-tests"), TableType.Blob, "00", compactPartitions: false, callback);
			public void Dispose() => Provider.Dispose();
		}

		private sealed class RecordingLog : IDataStoreTableLog
		{
			public Func<Task> Read { get; set; } = () => Task.CompletedTask;
			public Func<CancellationToken, Task> Append { get; set; } = _ => Task.CompletedTask;
			public int ReadCount;
			public TableType Type => TableType.Blob;
			public KeyspaceId Keyspace => new("latency-tests");
			public string Prefix => "00";
			public bool ReadRecentValueSupported => false;
			public Task InsertAsync(DataStorePartitionKey key, byte[] data, CancellationToken cancellationToken = default) => Append(cancellationToken);
			public async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> GetEntriesAsync(DataStoreSegmentId? startSegment = null, Action<DataStoreSegmentId, Exception>? onSegmentSkipped = null, [EnumeratorCancellation] CancellationToken cancellationToken = default)
			{
				Interlocked.Increment(ref ReadCount);
				await Read();
				cancellationToken.ThrowIfCancellationRequested();
				yield break;
			}
			public Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key) => Task.FromResult<byte[]?>(null);
			public Task FlushAsync() => Task.CompletedTask;
			public Task DownloadLogSegmentAsync(DataStoreSegmentId segmentId, CancellationToken cancellationToken) => Task.CompletedTask;
			public Task ReconcileLogEntriesAsync(bool allowUploads = true, CancellationToken cancellationToken = default) => Task.CompletedTask;
			public Task DropPartitionAsync(CancellationToken cancellationToken) => Task.CompletedTask;
			public Task<int> RunGarbageCollectionAsync(CancellationToken cancellationToken) => Task.FromResult(0);
		}
	}
}
