// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.ComponentModel.DataAnnotations;
using System.Diagnostics.Metrics;
using System.Net;
using System.Threading;
using System.Threading.Tasks;
using Cassandra;
using Jupiter.Common;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit
{
	[TestClass]
	public class LastAccessTests
	{
		private static readonly NamespaceId s_ns = new NamespaceId("last-access");
		private static readonly BucketId s_bucket = new BucketId("bucket");

		[TestMethod]
		public async Task ConcurrentTouchesCoalesceAndPreserveLocalObservationTimeAsync()
		{
			using Fixture fixture = new Fixture();
			LastAccessTrackerReference tracker = fixture.Tracker;
			LastAccessRecord key = Record("hot");
			DateTime before = DateTime.UtcNow;
			Task[] writers = new Task[8];
			TaskCompletionSource start = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			for (int writer = 0; writer < writers.Length; writer++)
			{
				writers[writer] = Task.Run(async () =>
				{
					await start.Task;
					for (int touch = 0; touch < 2000; touch++)
					{
						Assert.IsTrue(tracker.TryTrackUsed(key));
					}
				});
			}
			start.SetResult();
			await Task.WhenAll(writers);
			DateTime after = DateTime.UtcNow;
			List<(LastAccessRecord, DateTime)> records = await tracker.GetLastAccessedRecords();
			Assert.HasCount(1, records);
			Assert.AreEqual(key, records[0].Item1);
			Assert.AreEqual(DateTimeKind.Local, records[0].Item2.Kind);
			Assert.IsTrue(records[0].Item2.ToUniversalTime() >= before);
			Assert.IsTrue(records[0].Item2.ToUniversalTime() <= after);
			Assert.HasCount(0, await tracker.GetLastAccessedRecords());

			before = DateTime.UtcNow;
			tracker.TryTrackUsed(key);
			records = await tracker.GetLastAccessedRecords();
			Assert.HasCount(1, records);
			Assert.IsTrue(records[0].Item2.ToUniversalTime() >= before);
		}

		[TestMethod]
		public async Task ConcurrentRollupsDoNotLoseAdmissionsAsync()
		{
			using Fixture fixture = new Fixture();
			LastAccessTrackerReference tracker = fixture.Tracker;
			Task[] writers = new Task[8];
			TaskCompletionSource start = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			for (int writer = 0; writer < writers.Length; writer++)
			{
				int partition = writer;
				writers[writer] = Task.Run(async () =>
				{
					await start.Task;
					for (int key = 0; key < 512; key++)
					{
						tracker.TryTrackUsed(Record($"{partition}-{key}"));
					}
				});
			}
			Task writing = Task.WhenAll(writers);
			HashSet<LastAccessRecord> collected = new HashSet<LastAccessRecord>();
			start.SetResult();
			do
			{
				foreach ((LastAccessRecord record, DateTime _) in await tracker.GetLastAccessedRecords())
				{
					Assert.IsTrue(collected.Add(record), "A single admission appeared in multiple rollups.");
				}
			}
			while (!writing.IsCompleted);
			await writing;
			foreach ((LastAccessRecord record, DateTime _) in await tracker.GetLastAccessedRecords())
			{
				Assert.IsTrue(collected.Add(record), "A single admission appeared in multiple rollups.");
			}
			Assert.HasCount(writers.Length * 512, collected);
		}

		[TestMethod]
		public void PolicyAndDefaultGcEligibilityAreShared()
		{
			using Fixture fixture = new Fixture();
			LastAccessRecord key = Record("key");
			fixture.Settings.EnableLastAccessTracking = false;
			Assert.IsFalse(fixture.Tracker.TryTrackUsed(key));
			fixture.Settings.EnableLastAccessTracking = true;
			fixture.NamespacePolicy.LastAccessTracking = false;
			Assert.IsFalse(fixture.Tracker.TryTrackUsed(key));
			fixture.NamespacePolicy.LastAccessTracking = true;
			foreach (NamespacePolicy.StoragePoolGCMethod mode in new[] { NamespacePolicy.StoragePoolGCMethod.None, NamespacePolicy.StoragePoolGCMethod.TTL, NamespacePolicy.StoragePoolGCMethod.Always })
			{
				fixture.GcSettings.DefaultGCPolicy = mode;
				Assert.IsFalse(fixture.Tracker.TryTrackUsed(key));
			}
			fixture.NamespacePolicy.GcMethod = NamespacePolicy.StoragePoolGCMethod.LastAccess;
			Assert.IsTrue(fixture.Tracker.TryTrackUsed(key));
			fixture.NamespacePolicy.GcMethod = NamespacePolicy.StoragePoolGCMethod.None;
			Assert.IsFalse(fixture.Policy.ShouldTrack(s_ns));
		}

		[TestMethod]
		[DataRow(false)]
		[DataRow(true)]
		public async Task SlowRollupsDoNotOverlapAndTouchesDuringWritesSurviveAsync(bool fail)
		{
			using Fixture fixture = new Fixture();
			TaskCompletionSource gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			ConcurrentQueue<DateTime> observations = new ConcurrentQueue<DateTime>();
			int active = 0;
			fixture.Store.Setup(s => s.UpdateLastAccessTimeAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<DateTime>(), It.IsAny<CancellationToken>()))
				.Returns(async (NamespaceId _, BucketId _, RefId _, DateTime observed, CancellationToken _) =>
				{
					Assert.AreEqual(1, Interlocked.Increment(ref active));
					try
					{
						observations.Enqueue(observed);
						if (observations.Count == 1)
						{
							await gate.Task;
							if (fail)
							{
								throw new InvalidOperationException("injected");
							}
						}
					}
					finally
					{
						Interlocked.Decrement(ref active);
					}
				});
			fixture.Tracker.TryTrackUsed(Record("hot"));
			using LastAccessBackgroundService service = fixture.Service();
			await service.StartAsync(CancellationToken.None);
			await WaitUntilAsync(() => observations.Count == 1);
			for (int touch = 0; touch < 1000; touch++)
			{
				Assert.IsTrue(fixture.Tracker.TryTrackUsed(Record("hot")));
			}
			fixture.Clock.Advance(TimeSpan.FromSeconds(10));
			Assert.AreEqual(1, observations.Count);
			Assert.AreEqual(1, fixture.Tracker.CachedKeyCount);
			gate.SetResult();
			await WaitUntilAsync(() => fixture.Clock.TimerCount == 1);
			fixture.Clock.Advance(TimeSpan.FromMilliseconds(1));
			await WaitUntilAsync(() => observations.Count == 2);
			await service.StopAsync(CancellationToken.None);
			DateTime[] written = observations.ToArray();
			Assert.AreEqual(2, written.Length);
			Assert.IsTrue(written[1] >= written[0]);
			Assert.AreEqual(0, fixture.Tracker.CachedKeyCount);
			Assert.IsFalse(service.Running);
		}

		[TestMethod]
		public void DatabaseFailuresBackOffToTheCapAndSuccessesRecover()
		{
			LastAccessWriteDelay delay = new LastAccessWriteDelay(1, 10);
			foreach (int expected in new[] { 2, 4, 8, 10, 10 })
			{
				delay.RecordFailure(new NoHostAvailableException(new Dictionary<IPEndPoint, Exception>()));
				Assert.AreEqual(expected, delay.Milliseconds);
			}
			for (int expected = 9; expected >= 1; expected--)
			{
				delay.RecordSuccess();
				Assert.AreEqual(expected, delay.Milliseconds);
			}
			delay.RecordSuccess();
			Assert.AreEqual(1, delay.Milliseconds);
			delay.RecordFailure(new InvalidOperationException("unrelated"));
			Assert.AreEqual(1, delay.Milliseconds);
			delay.RecordFailure(new RemoteServiceException("Scylla wrapper", new TimeoutException("injected")));
			Assert.AreEqual(2, delay.Milliseconds);
			delay.RecordFailure(new AggregateException(new InvalidOperationException("other backend"), new NoHostAvailableException(new Dictionary<IPEndPoint, Exception>())));
			Assert.AreEqual(4, delay.Milliseconds);
		}

		[TestMethod]
		public async Task FailedAndMissingRecordsDoNotAbortTheSnapshotAndAttemptsPayTheAdaptiveDelayAsync()
		{
			using Fixture fixture = new Fixture();
			List<(LastAccessRecord, DateTime)> records = new List<(LastAccessRecord, DateTime)>();
			for (int index = 0; index < 6; index++)
			{
				records.Add((Record($"key-{index}"), DateTime.Now));
			}
			Mock<ILastAccessCache<LastAccessRecord>> cache = new Mock<ILastAccessCache<LastAccessRecord>>();
			cache.Setup(c => c.GetLastAccessedRecords()).ReturnsAsync(records);
			ConcurrentQueue<long> starts = new ConcurrentQueue<long>();
			fixture.Store.Setup(s => s.UpdateLastAccessTimeAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<DateTime>(), It.IsAny<CancellationToken>()))
				.Returns((NamespaceId ns, BucketId bucket, RefId key, DateTime _, CancellationToken _) =>
				{
					starts.Enqueue(fixture.Clock.GetTimestamp());
					return starts.Count switch
					{
						1 => Task.FromException(new NoHostAvailableException(new Dictionary<IPEndPoint, Exception>())),
						2 => Task.FromException(new RemoteServiceException("Scylla wrapper", new TimeoutException("injected"))),
						3 => Task.FromException(new InvalidOperationException("unrelated")),
						4 => Task.FromException(new RefNotFoundException(ns, bucket, key)),
						_ => Task.CompletedTask
					};
				});
			using LastAccessBackgroundService service = fixture.Service(cache.Object);
			await service.StartAsync(CancellationToken.None);
			int[] delays = { 2, 4, 4, 4, 3 };
			for (int index = 0; index < delays.Length; index++)
			{
				await WaitUntilAsync(() => starts.Count == index + 1 && fixture.Clock.TimerCount == 1);
				fixture.Clock.Advance(TimeSpan.FromMilliseconds(delays[index] - 1));
				Assert.AreEqual(index + 1, starts.Count);
				fixture.Clock.Advance(TimeSpan.FromMilliseconds(1));
				await WaitUntilAsync(() => starts.Count == index + 2);
			}
			await service.StopAsync(CancellationToken.None);
			long[] actual = starts.ToArray();
			Assert.AreEqual(6, actual.Length);
			for (int index = 0; index < delays.Length; index++)
			{
				Assert.AreEqual(TimeSpan.FromMilliseconds(delays[index]), fixture.Clock.GetElapsedTime(actual[index], actual[index + 1]));
			}
			Assert.HasCount(0, records);
		}

		[TestMethod]
		public async Task CachedAndProcessingMetricsIncludeTouchesDuringABlockedWriteAsync()
		{
			using Fixture fixture = new Fixture();
			ConcurrentDictionary<string, int> gauges = new ConcurrentDictionary<string, int>();
			using MeterListener listener = new MeterListener();
			listener.InstrumentPublished = (instrument, subscriber) =>
			{
				if (ReferenceEquals(instrument.Meter, fixture.Meter))
				{
					subscriber.EnableMeasurementEvents(instrument);
				}
			};
			listener.SetMeasurementEventCallback<int>((instrument, value, _, _) => gauges[instrument.Name] = value);
			listener.Start();
			TaskCompletionSource gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			int calls = 0;
			fixture.Store.Setup(s => s.UpdateLastAccessTimeAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<DateTime>(), It.IsAny<CancellationToken>()))
				.Returns(() =>
				{
					Interlocked.Increment(ref calls);
					return gate.Task;
				});
			fixture.Tracker.TryTrackUsed(Record("first"));
			fixture.Tracker.TryTrackUsed(Record("second"));
			listener.RecordObservableInstruments();
			Assert.AreEqual(2, gauges["last_access.cached_keys"]);
			using LastAccessBackgroundService service = fixture.Service();
			await service.StartAsync(CancellationToken.None);
			await WaitUntilAsync(() => Volatile.Read(ref calls) == 1);
			fixture.Tracker.TryTrackUsed(Record("first"));
			listener.RecordObservableInstruments();
			Assert.AreEqual(1, gauges["last_access.cached_keys"]);
			Assert.AreEqual(2, gauges["last_access.processing_records"]);
			Assert.AreEqual(1, gauges["last_access.active_operations"]);
			Assert.AreEqual(1, gauges["last_access.coordinators"]);
			Assert.AreEqual(1, gauges["last_access.write_delay"]);
			await service.StopAsync(CancellationToken.None).WaitAsync(TimeSpan.FromSeconds(5));
			listener.RecordObservableInstruments();
			Assert.AreEqual(0, gauges["last_access.processing_records"]);
			Assert.AreEqual(0, gauges["last_access.coordinators"]);
			Assert.AreEqual(1, gauges["last_access.active_operations"], "The backend ignored cancellation and is still in flight.");
			gate.SetException(new NoHostAvailableException(new Dictionary<IPEndPoint, Exception>()));
			await WaitUntilAsync(() =>
			{
				listener.RecordObservableInstruments();
				return gauges["last_access.active_operations"] == 0;
			});
			Assert.AreEqual(1, calls);
			Assert.AreEqual(0, fixture.Clock.TimerCount);
		}

		[TestMethod]
		public async Task PolicyChangesBeforeDispatchSkipQueuedRecordsAsync()
		{
			using Fixture fixture = new Fixture();
			fixture.Tracker.TryTrackUsed(Record("key"));
			fixture.NamespacePolicy.LastAccessTracking = false;
			using LastAccessBackgroundService service = fixture.Service();
			await service.StartAsync(CancellationToken.None);
			await WaitUntilAsync(() => fixture.Clock.TimerCount == 1);
			await service.StopAsync(CancellationToken.None);
			fixture.Store.Verify(s => s.UpdateLastAccessTimeAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<DateTime>(), It.IsAny<CancellationToken>()), Times.Never);
			Assert.AreEqual(0, fixture.Tracker.CachedKeyCount);
		}

		[TestMethod]
		public void InvalidDelaysFailAtStartup()
		{
			using Fixture fixture = new Fixture();
			fixture.Settings.LastAccessWriteDelayMs = 0;
			Assert.ThrowsExactly<ValidationException>(() =>
			{
				using LastAccessBackgroundService service = fixture.Service();
			});
			fixture.Settings.LastAccessWriteDelayMs = 5;
			fixture.Settings.LastAccessMaxWriteDelayMs = 4;
			ArgumentException exception = Assert.ThrowsExactly<ArgumentException>(() =>
			{
				using LastAccessBackgroundService service = fixture.Service();
			});
			Assert.AreEqual("settings", exception.ParamName);
		}

		private static LastAccessRecord Record(string name) => new LastAccessRecord(s_ns, s_bucket, RefId.FromName(name));

		private static async Task WaitUntilAsync(Func<bool> condition)
		{
			using CancellationTokenSource timeout = new CancellationTokenSource(TimeSpan.FromSeconds(5));
			while (!condition())
			{
				await Task.Delay(1, timeout.Token);
			}
		}

		private sealed class Fixture : IDisposable
		{
			public Meter Meter { get; } = new Meter("last-access-test");
			public UnrealCloudDDCSettings Settings { get; } = new UnrealCloudDDCSettings { LastAccessRollupFrequencySeconds = 1 };
			public GCSettings GcSettings { get; } = new GCSettings();
			public NamespacePolicy NamespacePolicy { get; } = new NamespacePolicy();
			public LastAccessTestClock Clock { get; } = new LastAccessTestClock();
			public Mock<IReferencesStore> Store { get; } = new Mock<IReferencesStore>();
			public LastAccessPolicy Policy { get; }
			public LastAccessTrackerReference Tracker { get; }

			public Fixture()
			{
				Policy = new LastAccessPolicy(Options(Settings), Options(GcSettings), Mock.Of<INamespacePolicyResolver>(p => p.GetPoliciesForNs(s_ns) == NamespacePolicy));
				Tracker = new LastAccessTrackerReference(Options(Settings), NullLogger<LastAccessTrackerReference>.Instance, Policy, Meter);
			}

			public LastAccessBackgroundService Service(ILastAccessCache<LastAccessRecord>? cache = null) => new LastAccessBackgroundService(Options(Settings), cache ?? Tracker, Store.Object, Policy, Meter, TracerProvider.Default.GetTracer("last-access-test"), NullLogger<LastAccessBackgroundService>.Instance, Clock);
			private static IOptionsMonitor<T> Options<T>(T value) where T : class => Mock.Of<IOptionsMonitor<T>>(m => m.CurrentValue == value);
			public void Dispose() => Meter.Dispose();
		}
	}
}
