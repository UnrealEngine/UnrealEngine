// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class BlockAdmissionTests
{
	private static DataStorePartitionKey Key(int value)
	{
		Span<byte> bytes = stackalloc byte[20];
		bytes.Clear();
		BinaryPrimitives.WriteInt32LittleEndian(bytes, value);
		return new(bytes);
	}

	private static DataStoreBlobRecord Record(int value) => new(new IoHash(new byte[20]), (ulong)value, (ulong)value);
	private static TaskCompletionSource Signal() => new(TaskCreationOptions.RunContinuationsAsynchronously);

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CancellationAfterReaderTimeoutStillInterruptsPublicationAsync(bool compact)
	{
		await using Fixture fixture = new();
		fixture.Settings.PartitionMergeMinEntries = fixture.Settings.PartitionMergeMaxEntries = 1;
		using BlockMaintenanceService coordinator = new(fixture.Options, NullLogger<BlockMaintenanceService>.Instance)
		{
			RetryInterval = TimeSpan.Zero,
			ReaderHandoffWaitLimit = TimeSpan.Zero,
		};
		BlockPartitionStore store = new(fixture.Options, new() { HandoffToReaders = true, MaxPublishRecords = 1 }, coordinator: coordinator);
		BlockReaderHandoff handoff = (BlockReaderHandoff)typeof(BlockPartitionStore).GetField("_readerHandoff", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(store)!;
		int cohort = -1;
		using CancellationTokenSource cancellation = new();
		try
		{
			for (int i = 0; i < 4; i++)
			{
				store.Upsert(Key(i), new(new byte[8], true), deferMerge: true);
			}
			if (compact)
			{
				Assert.IsTrue(await store.ReclaimAsync(default));
				store.Remove(Key(0), deferMerge: true);
				Assert.IsTrue(await store.TryPackPendingAsync(default));
				using (BlockMaintenanceBudget.Lease held = coordinator.Budget.TryReserve(1)!)
				{
					Assert.IsFalse(await store.ReclaimAsync(default));
				}
			}
			else
			{
				store.MergeIfDue();
			}
			int batches = 0;
			void AfterBatch()
			{
				if (++batches == 2)
				{
					Assert.IsTrue(handoff.HasPendingHandoff);
					cancellation.Cancel();
				}
			}
			store.BetweenFlushPublishBatches = AfterBatch;
			store.BetweenCompactionPublishBatches = AfterBatch;
			cohort = handoff.Enter();
			await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => coordinator.RunNextAsync(false, cancellation.Token));
			Assert.AreEqual(2, batches, "Actual cancellation must still stop publication after a timed-out reader handoff.");
			Assert.AreEqual((0L, 0L, 0), coordinator.Budget.Usage);
			store.BetweenFlushPublishBatches = null;
			store.BetweenCompactionPublishBatches = null;
			handoff.Exit(cohort);
			cohort = -1;
			Assert.IsTrue(await store.ReclaimAsync(default));
			Assert.AreEqual(compact ? 3 : 4, store.Count);
			Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
			Assert.AreEqual((0L, 0L, 0), coordinator.Budget.Usage);
		}
		finally
		{
			if (cohort >= 0)
			{
				handoff.Exit(cohort);
			}
			store.Clear();
		}
	}

	[TestMethod]
	public async Task ReservationOnlyPressureWaitsForPackablePublicationAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { MaxPendingBytes = 100 }, coordinator: fixture.Coordinator);
		try
		{
			byte[] payload = new byte[100];
			using BlockPartitionStore.WriteReservation reservation = store.ReserveWrite(Key(1), payload);
			Assert.ThrowsExactly<PartitionAdmissionException>(() => store.ReserveWrite(Key(2), new byte[1]));
			Assert.AreEqual(0, fixture.Coordinator.PendingWork, "Reservations alone must not enqueue empty turns.");
			reservation.Publish(new(payload, true));
			store.MergeIfDue();
			Assert.AreEqual(1, fixture.Coordinator.PendingWork);
			await fixture.Coordinator.RunNextAsync(false, default);
			Assert.AreEqual(0, store.GetStatistics().PendingEntries);
			Assert.AreEqual(0, fixture.Coordinator.PendingWork);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	[DataRow(1)]
	[DataRow(2)]
	public async Task ScheduledReaderTimeoutFinishesBlockAndDefersHandoffAsync(int records)
	{
		await using Fixture fixture = new();
		fixture.Settings.PartitionMergeMinEntries = fixture.Settings.PartitionMergeMaxEntries = 1;
		using BlockMaintenanceService coordinator = new(fixture.Options, NullLogger<BlockMaintenanceService>.Instance)
		{
			RetryInterval = TimeSpan.Zero,
			ReaderHandoffWaitLimit = TimeSpan.FromMilliseconds(10),
		};
		BlockPartitionStore store = new(fixture.Options, new() { HandoffToReaders = true, MaxPublishRecords = 1 }, coordinator: coordinator);
		using ManualResetEventSlim admitted = new(), release = new();
		Task<bool> reader = Task.FromResult(false);
		try
		{
			for (int i = 0; i < records; i++)
			{
				store.Upsert(Key(i), new(new byte[8], true), deferMerge: true);
			}
			store.AfterReadAdmission = () =>
			{
				admitted.Set();
				Assert.IsTrue(release.Wait(TimeSpan.FromSeconds(5)));
			};
			store.BeforeFlushPublish = () =>
			{
				reader = Task.Run(() => store.TryGetValue(Key(0), out _));
				Assert.IsTrue(admitted.Wait(TimeSpan.FromSeconds(5)));
			};
			store.MergeIfDue();
			await coordinator.RunNextAsync(false, default);
			Assert.AreEqual(0, store.GetStatistics().PendingEntries);
			Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
			Assert.AreEqual(1, coordinator.PendingWork, "Final publication still owes the reader handoff.");
			Assert.AreEqual((0L, 0L, 0), coordinator.Budget.Usage);
			long copied = store.GetStatistics().FlushCopiedBytes;
			await coordinator.RunNextAsync(false, default);
			Assert.AreEqual(copied, store.GetStatistics().FlushCopiedBytes, "An unfinished entry handoff must yield before copying.");
			store.BeforeFlushPublish = null;
			release.Set();
			Assert.IsTrue(await reader.WaitAsync(TimeSpan.FromSeconds(5)));
			await coordinator.RunNextAsync(false, default);
			Assert.AreEqual(0, coordinator.PendingWork);
			Assert.AreEqual(0, store.GetStatistics().PendingEntries);
			Assert.AreEqual(records, store.Count);
			Assert.AreEqual((0L, 0L, 0), coordinator.Budget.Usage);
		}
		finally
		{
			release.Set();
			try
			{
				await reader.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				store.Clear();
			}
		}
	}

	[TestMethod]
	public async Task WeightedTurnsRotatePeersAndKeepBothIntentsAsync()
	{
		await using Fixture fixture = new();
		List<string> turns = new();
		Task<BlockRetryOutcome> Run(string name)
		{
			turns.Add(name);
			return Task.FromResult(BlockRetryOutcome.More);
		}
		object pressured = new();
		fixture.Coordinator.SchedulePacking(pressured, _ => Run("p1"), true, "Blob");
		fixture.Coordinator.SchedulePacking(new object(), _ => Run("p2"), true, "Blob");
		fixture.Coordinator.SchedulePacking(new object(), _ => Run("normal"), false, "Blob");
		fixture.Coordinator.ScheduleReclamation(pressured, _ => Run("reclaim"), "Blob");
		Assert.AreEqual(3, fixture.Coordinator.PendingWork, "Backlog counts distinct owners, not intents.");
		for (int i = 0; i < 22; i++)
		{
			Assert.IsTrue(await fixture.Coordinator.RunNextAsync(false, default));
		}
		string[] round = ["p1", "p2", "p1", "p2", "p1", "p2", "p1", "p2", "normal", "normal", "reclaim"];
		CollectionAssert.AreEqual(round.Concat(round).ToArray(), turns);
		fixture.Coordinator.Forget(pressured);
		Assert.AreEqual(2, fixture.Coordinator.PendingWork);
	}

	[TestMethod]
	public async Task NewlyPressuredPackingBypassesThousandsOfReclamationsAsync()
	{
		await using Fixture fixture = new();
		int reclaimed = 0, packed = 0;
		for (int i = 0; i < 4000; i++)
		{
			fixture.Coordinator.ScheduleReclamation(new object(), _ =>
			{
				reclaimed++;
				return Task.FromResult(BlockRetryOutcome.Complete);
			}, "Ref");
		}
		await fixture.Coordinator.RunNextAsync(false, default);
		fixture.Coordinator.SchedulePacking(new object(), _ =>
		{
			packed++;
			return Task.FromResult(BlockRetryOutcome.Complete);
		}, true, "Ref");
		await fixture.Coordinator.RunNextAsync(false, default);
		Assert.AreEqual(1, reclaimed);
		Assert.AreEqual(1, packed);
	}

	[TestMethod]
	public async Task DuplicateRequestsKeepPeerOrderAndDeferralBackoffAsync()
	{
		await using Fixture fixture = new();
		using BlockMaintenanceService coordinator = new(fixture.Options, NullLogger<BlockMaintenanceService>.Instance) { RetryInterval = TimeSpan.FromHours(1) };
		object first = new(), second = new();
		List<int> calls = new();
		Task<BlockRetryOutcome> Run(int value)
		{
			calls.Add(value);
			return Task.FromResult(BlockRetryOutcome.Deferred);
		}
		coordinator.SchedulePacking(first, _ => Run(1), false, "Blob");
		coordinator.SchedulePacking(second, _ => Run(2), false, "Blob");
		for (int i = 0; i < 1000; i++)
		{
			coordinator.SchedulePacking(first, _ => Run(1), false, "Blob");
		}
		await coordinator.RunNextAsync(false, default);
		coordinator.SchedulePacking(first, _ => Run(1), true, "Blob");
		await coordinator.RunNextAsync(false, default);
		Assert.IsFalse(await coordinator.RunNextAsync(false, default), "Promotion must preserve denial backoff.");
		CollectionAssert.AreEqual(new[] { 1, 2 }, calls);
		coordinator.Forget(first);
		coordinator.Forget(second);
		Assert.AreEqual(0, coordinator.PendingWork);
		Assert.IsFalse(await coordinator.RunNextAsync(false, default));
	}

	[TestMethod]
	public async Task ForgottenRunningCompletionCannotDelayReplacementAsync()
	{
		await using Fixture fixture = new();
		using BlockMaintenanceService coordinator = new(fixture.Options, NullLogger<BlockMaintenanceService>.Instance) { RetryInterval = TimeSpan.FromHours(1) };
		object owner = new();
		TaskCompletionSource entered = Signal(), release = Signal();
		coordinator.SchedulePacking(owner, async _ =>
		{
			entered.TrySetResult();
			await release.Task;
			return BlockRetryOutcome.Deferred;
		}, false, "Blob");
		Task turn = coordinator.RunNextAsync(false, default);
		await entered.Task;
		int replacements = 0;
		try
		{
			coordinator.Forget(owner);
			coordinator.SchedulePacking(owner, _ =>
			{
				replacements++;
				return Task.FromResult(BlockRetryOutcome.Complete);
			}, true, "Blob");
		}
		finally
		{
			release.TrySetResult();
		}
		await turn;
		Assert.IsTrue(await coordinator.RunNextAsync(false, default));
		Assert.AreEqual(1, replacements);
		Assert.AreEqual(0, coordinator.PendingWork);
	}

	[TestMethod]
	public async Task PromotionWhileRunningKeepsNewRequestAndPriorityAsync()
	{
		await using Fixture fixture = new();
		object owner = new();
		TaskCompletionSource entered = Signal(), release = Signal();
		fixture.Coordinator.SchedulePacking(owner, async _ =>
		{
			entered.TrySetResult();
			await release.Task;
			return BlockRetryOutcome.Complete;
		}, false, "Blob");
		Task turn = fixture.Coordinator.RunNextAsync(false, default);
		await entered.Task;
		int calls = 0;
		try
		{
			fixture.Coordinator.SchedulePacking(owner, _ =>
			{
				calls++;
				return Task.FromResult(BlockRetryOutcome.Complete);
			}, true, "Blob");
			Assert.IsFalse(await fixture.Coordinator.RunNextAsync(false, default), "A running intent cannot acquire a second ready node.");
		}
		finally
		{
			release.TrySetResult();
		}
		await turn;
		await fixture.Coordinator.RunNextAsync(false, default);
		Assert.AreEqual(1, calls);
		Assert.AreEqual(0, fixture.Coordinator.PendingWork);
	}

	[TestMethod]
	public async Task PendingPressureCountsReservationsAndUsesHysteresisAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { TargetBlockBytes = 100, MaxBlockRecords = 1, MaxPendingBytes = 100, MaxPendingEntries = 100 }, coordinator: fixture.Coordinator);
		try
		{
			store.Upsert(Key(1), new(new byte[25], true), deferMerge: true);
			using (BlockPartitionStore.WriteReservation reservation = store.ReserveWrite(Key(2), new byte[50]))
			{
				Assert.IsTrue(store.PackingUnderPressure);
			}
			Assert.IsFalse(store.PackingUnderPressure);
			using (BlockPartitionStore.WriteReservation direct = store.ReserveWrite(Key(3), new byte[101]))
			{
				Assert.IsFalse(store.PackingUnderPressure, "Direct reservations do not consume pending capacity.");
			}
			store.Upsert(Key(2), new(new byte[35], true), deferMerge: true);
			Assert.IsFalse(store.PackingUnderPressure);
			store.Upsert(Key(3), new(new byte[15], true), deferMerge: true);
			Assert.IsTrue(store.PackingUnderPressure);
			store.Upsert(Key(3), new(new byte[10], true), deferMerge: true);
			Assert.IsTrue(store.PackingUnderPressure, "Pressure persists between the watermarks.");
			store.MergeIfDue();
			await fixture.Coordinator.RunNextAsync(false, default);
			Assert.AreEqual(45L, store.GetStatistics().PendingBytes);
			Assert.IsFalse(store.PackingUnderPressure);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	public async Task EntryPressureAndRejectedCapacityPromotePackingAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { MaxPendingBytes = long.MaxValue, MaxPendingEntries = 4, MaxBlockRecords = 1 }, coordinator: fixture.Coordinator);
		try
		{
			store.Upsert(Key(1), new(new byte[1], true), deferMerge: true);
			store.Upsert(Key(2), new(new byte[1], true), deferMerge: true);
			Assert.IsFalse(store.PackingUnderPressure);
			using (BlockPartitionStore.WriteReservation reservation = store.ReserveWrite(Key(3), new byte[1]))
			{
				Assert.IsTrue(store.PackingUnderPressure);
			}
			Assert.IsFalse(store.PackingUnderPressure);
			store.Upsert(Key(3), new(new byte[1], true), deferMerge: true);
			store.MergeIfDue();
			await fixture.Coordinator.RunNextAsync(false, default);
			Assert.IsFalse(store.PackingUnderPressure);
		}
		finally
		{
			store.Clear();
		}
		BlockPartitionStore bytes = new(fixture.Options, new() { TargetBlockBytes = 100, MaxPendingBytes = 100, MaxPendingEntries = int.MaxValue }, coordinator: fixture.Coordinator);
		try
		{
			bytes.Upsert(Key(1), new(new byte[40], true), deferMerge: true);
			Assert.ThrowsExactly<PartitionAdmissionException>(() => bytes.ReserveWrite(Key(2), new byte[70]));
			Assert.IsTrue(bytes.PackingUnderPressure, "A rejection promotes even below the high watermark.");
			await fixture.Coordinator.RunNextAsync(false, default);
			Assert.IsFalse(bytes.PackingUnderPressure);
		}
		finally
		{
			bytes.Clear();
		}
	}

	[TestMethod]
	public void BoundedReaderWaitPreservesBothCohortsAndCancellation()
	{
		BlockReaderHandoff handoff = new();
		int first = handoff.Enter();
		Assert.IsFalse(handoff.TryWait(TimeSpan.Zero, default));
		int second = handoff.Enter();
		Assert.AreNotEqual(first, second);
		Assert.IsFalse(handoff.TryWait(TimeSpan.Zero, default));
		handoff.Exit(first);
		Assert.IsFalse(handoff.TryWait(TimeSpan.Zero, default));
		Assert.IsTrue(handoff.HasPendingHandoff);
		using CancellationTokenSource cancellation = new();
		cancellation.Cancel();
		Assert.ThrowsExactly<OperationCanceledException>(() => handoff.TryWait(TimeSpan.Zero, cancellation.Token));
		handoff.Exit(second);
		Assert.IsTrue(handoff.TryWait(TimeSpan.Zero, default));
		Assert.IsFalse(handoff.HasPendingHandoff);
		Assert.AreEqual((2L, 2L, 0), handoff.GetStatistics());
	}

	[TestMethod]
	public async Task ReclamationAdvancesWhilePackingStillHasPendingWritesAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { TargetBlockBytes = 64, MaxBlockRecords = 2, MaxPendingBytes = 1024 }, coordinator: fixture.Coordinator);
		try
		{
			store.Upsert(Key(1), new(new byte[32], true), deferMerge: true);
			store.Upsert(Key(2), new(new byte[32], true), deferMerge: true);
			Assert.IsTrue(await store.ReclaimAsync(default));
			store.Remove(Key(1), deferMerge: true);
			for (int i = 3; i < 10; i++)
			{
				store.Upsert(Key(i), new(new byte[32], true), deferMerge: true);
			}
			using (BlockMaintenanceBudget.Lease held = fixture.Coordinator.Budget.TryReserve(1)!)
			{
				Assert.IsFalse(await store.ReclaimAsync(default));
			}
			int next = 10, compacted = 0;
			store.BeforeFlushPublish = () =>
			{
				store.Upsert(Key(next++), new(new byte[32], true), deferMerge: true);
				store.Upsert(Key(next++), new(new byte[32], true), deferMerge: true);
			};
			store.BeforeCompactionPublish = () =>
			{
				Assert.IsTrue(store.GetStatistics().PendingEntries > 0);
				compacted++;
			};
			for (int i = 0; i < 11; i++)
			{
				BlockStoreStatistics before = store.GetStatistics();
				await fixture.Coordinator.RunNextAsync(false, default);
				BlockStoreStatistics after = store.GetStatistics();
				Assert.IsTrue(after.FlushCount - before.FlushCount + after.CompactionCount - before.CompactionCount <= 1);
			}
			Assert.AreEqual(1, compacted);
			Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
			Assert.IsTrue(store.GetStatistics().PendingEntries > 0);
			Assert.AreEqual((0L, 0L, 0), fixture.Coordinator.Budget.Usage);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	[DataRow("queued")]
	[DataRow("missing")]
	[DataRow("disabled")]
	[DataRow("stopped")]
	[DataRow("cold")]
	public async Task SegmentAdmissionLoggingRequiresQueuedReplayAsync(string state)
	{
		await using Fixture fixture = new(pendingEntries: 1, coordinated: state != "missing", maintenanceEnabled: state != "disabled");
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		DataStoreNewSegmentMessage message = new(new("admission"), TableType.Blob, "00", segment);
		if (state == "cold")
		{
			fixture.BeforeReplay = () => Task.FromException(new PartitionAdmissionException("cold load pressure"));
		}
		else
		{
			await fixture.Partition.EnsureHydrationAsync(default);
			fixture.AddRemote(segment, Key(1), DataStoreBlobRecord.Serialize(Record(1)));
			fixture.AddRemote(segment, Key(2), DataStoreBlobRecord.Serialize(Record(2)));
		}
		if (state == "stopped")
		{
			await fixture.Coordinator.StopAsync(default);
		}
		LoggedSegment logged;
		using (BlockMaintenanceBudget.Lease held = fixture.Coordinator.Budget.TryReserve(1)!)
		{
			logged = await LogSegmentEventAsync(message, () => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		}
		if (state == "queued")
		{
			Assert.AreEqual(LogLevel.Information, logged.Level);
			Assert.IsNull(logged.Exception);
			StringAssert.Contains(logged.Message, "background retry queued", StringComparison.Ordinal);
			StringAssert.Contains(logged.Message, "Blob admission 00", StringComparison.Ordinal);
			StringAssert.Contains(logged.Message, segment.ToString(), StringComparison.Ordinal);
			StringAssert.Contains(logged.Message, "pending entry limit", StringComparison.Ordinal);
			Assert.IsTrue(fixture.Partition.IsDegraded);
			await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => fixture.Partition.FindAsync(Key(99), false, true, default));
			await fixture.Coordinator.StartAsync(default);
			await EventuallyAsync(() => fixture.Store.Count == 2 && fixture.Coordinator.PendingWork == 0);
			Assert.IsFalse(fixture.Partition.IsDegraded);
		}
		else
		{
			Assert.AreEqual(LogLevel.Error, logged.Level);
			Assert.IsInstanceOfType<PartitionAdmissionException>(logged.Exception);
			Assert.IsFalse(((PartitionAdmissionException)logged.Exception).ReplayRetryScheduled);
			Assert.AreEqual(0, fixture.Coordinator.PendingWork);
		}
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task SegmentPermanentAndUnexpectedFailuresRemainErrorsAsync(bool download, bool capacity)
	{
		Exception failure = capacity ? new PartitionCapacityException("record capacity") : new IOException("segment I/O failure");
		DataStoreNewSegmentMessage message = new(new("admission"), TableType.Blob, "00", DataStoreSegmentId.NewId());
		bool replayed = false;
		LoggedSegment logged = await LogSegmentEventAsync(message, () =>
		{
			replayed = true;
			return Task.FromException(failure);
		}, download ? failure : null);
		Assert.AreEqual(LogLevel.Error, logged.Level);
		Assert.AreSame(failure, logged.Exception);
		Assert.AreEqual(!download, replayed);
	}

	[TestMethod]
	public async Task DownloadFailureDoesNotUseReplayRetryMarkerAsync()
	{
		PartitionAdmissionException failure = new("download pressure") { ReplayRetryScheduled = true };
		DataStoreNewSegmentMessage message = new(new("admission"), TableType.Blob, "00", DataStoreSegmentId.NewId());
		LoggedSegment logged = await LogSegmentEventAsync(message, () => throw new AssertFailedException("Replay must not start after download failure."), failure);
		Assert.AreEqual(LogLevel.Error, logged.Level);
		Assert.AreSame(failure, logged.Exception);
	}

	private readonly record struct LoggedSegment(LogLevel Level, string Message, Exception? Exception);

	private sealed class SegmentLogger : ILogger<DataStoreTableLogService>
	{
		public TaskCompletionSource<LoggedSegment> Completion { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			Completion.TrySetResult(new(logLevel, formatter(state, exception), exception));
		}
	}

	private static async Task<LoggedSegment> LogSegmentEventAsync(DataStoreNewSegmentMessage message, Func<Task> replay, Exception? downloadFailure = null)
	{
		DirectoryInfo directory = Directory.CreateTempSubdirectory("segment-admission-logging-");
		try
		{
			DataStoreSettings settings = new() { RootDir = directory.FullName };
			UnrealCloudDDCSettings global = new() { DataStoreImplementation = UnrealCloudDDCSettings.DataStoreImplementations.Filesystem };
			Mock<ICloudEventSource> events = new();
			Action<DataStoreNewSegmentMessage>? segmentHandler = null;
			events.SetupAdd(x => x.OnNewDataStoreSegment += It.IsAny<Action<DataStoreNewSegmentMessage>>())
				.Callback<Action<DataStoreNewSegmentMessage>>(handler => segmentHandler += handler);
			Mock<IDataStoreObjectStore> objects = new();
			objects.Setup(x => x.GetFileAsync(It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<FileInfo>(), It.IsAny<CancellationToken>()))
				.Returns(async () =>
				{
					await Task.Yield();
					if (downloadFailure != null)
					{
						throw downloadFailure;
					}
					return true;
				});
			Mock<IDataStoreTableService> tables = new();
			tables.Setup(x => x.IsLocal(It.IsAny<TableType>())).Returns(true);
			tables.Setup(x => x.IncrementallyHydratePrefixAsync(message.Type, message.KeyspaceId, message.Prefix, message.SegmentId, It.IsAny<CancellationToken>()))
				.Returns(replay);
			ServiceCollection services = new();
			services.AddLogging();
			services.AddSingleton(Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings));
			services.AddSingleton(Mock.Of<IOptionsMonitor<GCSettings>>(m => m.CurrentValue == new GCSettings()));
			services.AddSingleton(objects.Object);
			services.AddSingleton(tables.Object);
			await using ServiceProvider provider = services.BuildServiceProvider();
			SegmentLogger logger = new();
			await using DataStoreTableLogService service = new(provider, objects.Object, events.Object,
				provider.GetRequiredService<IOptionsMonitor<DataStoreSettings>>(), Mock.Of<IOptionsMonitor<UnrealCloudDDCSettings>>(m => m.CurrentValue == global),
				logger, TracerProvider.Default.GetTracer("segment-admission-logging-tests"));
			try
			{
				Assert.IsNotNull(segmentHandler);
				segmentHandler(message);
				return await logger.Completion.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				foreach (IDisposable log in service.GetAllLogs().OfType<IDisposable>())
				{
					log.Dispose();
				}
			}
		}
		finally
		{
			directory.Delete(recursive: true);
		}
	}

	[TestMethod]
	public async Task CopiedReservationCannotReleaseOrPublishAReusedStateAsync()
	{
		await using Fixture fixture = new();
		byte[] firstPayload = new byte[4], nextPayload = new byte[8];
		BlockPartitionStore.WriteReservation first = fixture.Store.ReserveWrite(Key(1), firstPayload);
		BlockPartitionStore.WriteReservation copy = first;
		first.Dispose();
		using BlockPartitionStore.WriteReservation next = fixture.Store.ReserveWrite(Key(1), nextPayload);
		copy.Dispose();
		Assert.AreEqual((8L, 1), (fixture.Store.GetAdmissionStatistics().ReservedBytes, fixture.Store.GetAdmissionStatistics().ReservedEntries));
		Assert.ThrowsExactly<InvalidOperationException>(() => copy.Publish(new(firstPayload, true)));
		Assert.AreEqual(8L, next.Publish(new(nextPayload, true)));
		Assert.ThrowsExactly<InvalidOperationException>(() => next.Publish(new(nextPayload, true)));
		Assert.AreEqual((0L, 0), (fixture.Store.GetAdmissionStatistics().ReservedBytes, fixture.Store.GetAdmissionStatistics().ReservedEntries));
	}

	[TestMethod]
	public async Task MismatchedPayloadDoesNotConsumeReservationAsync()
	{
		await using Fixture fixture = new();
		byte[] payload = new byte[8];
		using BlockPartitionStore.WriteReservation admission = fixture.Store.ReserveWrite(Key(1), payload);
		Assert.ThrowsExactly<InvalidOperationException>(() => admission.Publish(new(new byte[8], true)));
		Assert.AreEqual(8L, fixture.Store.GetAdmissionStatistics().ReservedBytes);
		Assert.AreEqual(8L, admission.Publish(new(payload, true)));
		Assert.AreEqual(0L, fixture.Store.GetAdmissionStatistics().ReservedBytes);
	}

	[TestMethod]
	public async Task ClearInvalidatesReservationWithoutReleasingLaterAdmissionAsync()
	{
		await using Fixture fixture = new();
		byte[] payload = new byte[8];
		using BlockPartitionStore.WriteReservation beforeClear = fixture.Store.ReserveWrite(Key(1), payload);
		fixture.Store.Clear();
		using BlockPartitionStore.WriteReservation afterClear = fixture.Store.ReserveWrite(Key(1), payload);
		beforeClear.Dispose();
		Assert.ThrowsExactly<InvalidOperationException>(() => beforeClear.Publish(new(payload, true)));
		Assert.AreEqual((8L, 1), (fixture.Store.GetAdmissionStatistics().ReservedBytes, fixture.Store.GetAdmissionStatistics().ReservedEntries));
		Assert.AreEqual(8L, afterClear.Publish(new(payload, true)));
		Assert.AreEqual(1, fixture.Store.Count);
	}

	[TestMethod]
	public async Task ConcurrentReservationCopiesReleaseOnlyOnceAsync()
	{
		await using Fixture fixture = new();
		byte[] payload = new byte[8];
		BlockPartitionStore.WriteReservation admission = fixture.Store.ReserveWrite(Key(1), payload);
		using BlockPartitionStore.WriteReservation other = fixture.Store.ReserveWrite(Key(2), payload);
		await Task.WhenAll(Enumerable.Range(0, 32).Select(_ => Task.Run(admission.Dispose)));
		Assert.AreEqual((8L, 1), (fixture.Store.GetAdmissionStatistics().ReservedBytes, fixture.Store.GetAdmissionStatistics().ReservedEntries));
		Assert.AreEqual(8L, other.Publish(new(payload, true)));
		Assert.AreEqual(0, fixture.Store.GetAdmissionStatistics().ReservedEntries);
	}

	[MethodImpl(MethodImplOptions.NoInlining)]
	private static WeakReference ReserveAndReleasePayload(BlockPartitionStore store)
	{
		byte[] payload = new byte[1024];
		using BlockPartitionStore.WriteReservation admission = store.ReserveWrite(Key(1), payload);
		return new(payload);
	}

	[TestMethod]
	public async Task CachedReservationDoesNotRetainReleasedPayloadAsync()
	{
		await using Fixture fixture = new();
		WeakReference payload = ReserveAndReleasePayload(fixture.Store);
		GC.Collect();
		GC.WaitForPendingFinalizers();
		GC.Collect();
		Assert.IsFalse(payload.IsAlive);
		Assert.AreEqual(0, fixture.Store.GetAdmissionStatistics().ReservedEntries);
		GC.KeepAlive(fixture.Store);
	}

	[TestMethod]
	public async Task RepeatedWriteReservationsHaveBoundedAllocationAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = fixture.Store;
		byte[] payload = new byte[8];
		for (int i = 0; i < 128; i++)
		{
			using BlockPartitionStore.WriteReservation warmup = store.ReserveWrite(Key(i), payload);
		}
		long before = GC.GetAllocatedBytesForCurrentThread();
		for (int i = 0; i < 4096; i++)
		{
			using BlockPartitionStore.WriteReservation admission = store.ReserveWrite(Key(i), payload);
		}
		long allocated = GC.GetAllocatedBytesForCurrentThread() - before;
		Assert.IsTrue(allocated < 4096L * 16, $"Write reservations allocated {allocated / 4096.0} bytes per operation.");
		Assert.AreEqual(0, store.GetAdmissionStatistics().ReservedEntries);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task OrdinaryPackingReusesCapacityAndReclamationReleasesItAsync(bool coordinated)
	{
		await using Fixture fixture = new();
		fixture.Settings.PartitionMergeMinEntries = fixture.Settings.PartitionMergeMaxEntries = 1;
		BlockPartitionStore store = new(fixture.Options, new() { TargetBlockBytes = 8192, MaxPendingEntries = 1024 }, coordinator: coordinated ? fixture.Coordinator : null);
		try
		{
			int capacity = 0;
			for (int cycle = 0; cycle < 2; cycle++)
			{
				for (int i = 0; i < 512; i++)
				{
					store.Upsert(Key(i), new(new byte[] { (byte)cycle }, true), deferMerge: true);
				}
				capacity = store.GetStatistics().PendingCapacity;
				store.MergeIfDue();
				if (coordinated)
				{
					await fixture.Coordinator.RunPassAsync(default);
				}
				Assert.AreEqual(0, store.GetStatistics().PendingEntries);
				Assert.AreEqual(capacity, store.GetStatistics().PendingCapacity);
				Assert.IsTrue(store.GetStatistics().PendingMetadataBytes > 0);
				Assert.AreEqual(512, store.Count);
				foreach (DataStorePartitionKey key in store.EnumerateKeys())
				{
					Assert.IsTrue(store.TryGetValue(key, out DataStorePartitionValue value));
					CollectionAssert.AreEqual(new byte[] { (byte)cycle }, value.GetFirstRow());
				}
			}
			Assert.IsTrue(capacity >= 512);
			Assert.IsTrue(await store.ReclaimAsync(default));
			Assert.IsTrue(store.GetStatistics().PendingCapacity <= 3);
			store.Upsert(Key(1000), new(new byte[1], true), deferMerge: true);
			store.Clear();
			Assert.AreEqual(0, store.GetStatistics().PendingCapacity);
			Assert.AreEqual(0L, store.GetStatistics().PendingMetadataBytes);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	public async Task ScheduledMaintenanceDiscoversRetainedCapacityWithoutPayloadWorkAsync()
	{
		await using Fixture fixture = new();
		for (int i = 0; i < 16; i++)
		{
			await fixture.Partition.InsertAsync(Key(i), Record(i), true, default);
		}
		fixture.Settings.PartitionMergeMinEntries = fixture.Settings.PartitionMergeMaxEntries = 1;
		fixture.Store.MergeIfDue();
		await fixture.Coordinator.RunPassAsync(default);
		Assert.AreEqual(0, fixture.Store.GetStatistics().PendingEntries);
		Assert.AreEqual(0L, fixture.Store.GetStatistics().ObsoletePayloadBytes);
		Assert.IsTrue(fixture.Store.GetStatistics().PendingCapacity > 3);
		Assert.AreEqual(PartitionMaintenanceReason.BlockReclamation, fixture.Partition.GetPendingMaintenance()!.Value.Reasons);
		Assert.AreEqual(PartitionMaintenanceOutcome.Reclaimed, await fixture.Partition.MaintainAsync(default));
		Assert.IsTrue(fixture.Store.GetStatistics().PendingCapacity <= 3);
		Assert.IsNull(fixture.Partition.GetPendingMaintenance());
		Assert.AreEqual(16, fixture.Store.Count);
	}

	[TestMethod]
	public async Task RetriedReclamationAlsoReleasesPendingCapacityAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = fixture.Store;
		for (int i = 0; i < 32; i++)
		{
			store.Upsert(Key(i), new(new byte[8], true), deferMerge: true);
		}
		store.BeforeFlushPublish = () => throw new OperationCanceledException();
		Assert.ThrowsExactly<OperationCanceledException>(() => store.Reclaim(default));
		store.BeforeFlushPublish = null;
		for (int i = 0; i < 10 && fixture.Coordinator.PendingWork != 0; i++)
		{
			await fixture.Coordinator.RunPassAsync(default);
		}
		Assert.AreEqual(0, fixture.Coordinator.PendingWork);
		Assert.AreEqual(0, store.GetStatistics().PendingEntries);
		Assert.IsTrue(store.GetStatistics().PendingCapacity <= 3);
		Assert.AreEqual(32, store.Count);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task DuplicateInsertPreservesTimestampAndChangesFinalizationWithoutPayloadReadAsync(bool packed, bool finalized)
	{
		await using Fixture fixture = new();
		await fixture.Partition.InsertAsync(Key(1), Record(1), !finalized, default);
		if (packed)
		{
			Assert.IsTrue(await fixture.Store.ReclaimAsync(default));
			Assert.AreEqual(0, fixture.Store.GetStatistics().PendingEntries);
		}
		Assert.IsTrue(fixture.Store.TryGetValue(Key(1), out DataStorePartitionValue before));
		fixture.Store.AfterReadAdmission = () => Assert.Fail("Insert must reuse its admission comparison without materializing the resident value.");
		try
		{
			await fixture.Partition.InsertAsync(Key(1), Record(1), finalized, default);
		}
		finally
		{
			fixture.Store.AfterReadAdmission = null;
		}
		Assert.AreEqual(1, fixture.AppendAttempts);
		Assert.IsTrue(fixture.Store.TryGetValue(Key(1), out DataStorePartitionValue after));
		Assert.AreEqual(before.LastLogWriteTimeUtc, after.LastLogWriteTimeUtc);
		Assert.AreEqual(finalized, after.IsFinalized);
		CollectionAssert.AreEqual(before.GetFirstRow(), after.GetFirstRow());
		Assert.AreEqual(0L, fixture.Store.GetAdmissionStatistics().ReservedBytes);
	}

	[TestMethod]
	[DataRow(false, "changed")]
	[DataRow(true, "changed")]
	[DataRow(false, "expired")]
	[DataRow(true, "expired")]
	[DataRow(false, "deleted")]
	[DataRow(true, "deleted")]
	public async Task InsertAppendsChangedExpiredOrDeletedPayloadWithoutPayloadReadAsync(bool packed, string state)
	{
		await using Fixture fixture = new();
		await fixture.Partition.InsertAsync(Key(1), Record(1), true, default);
		if (state == "expired")
		{
			fixture.Store.Upsert(Key(1), new(DataStoreBlobRecord.Serialize(Record(1)), true, DateTime.UtcNow.AddDays(-8)), deferMerge: true);
		}
		if (packed)
		{
			Assert.IsTrue(await fixture.Store.ReclaimAsync(default));
			Assert.AreEqual(0, fixture.Store.GetStatistics().PendingEntries);
		}
		if (state == "deleted")
		{
			await fixture.Partition.DeleteAsync(Key(1), default);
		}
		int appends = fixture.AppendAttempts;
		DataStoreBlobRecord record = Record(state == "changed" ? 2 : 1);
		fixture.Store.AfterReadAdmission = () => Assert.Fail("Insert must not read the old payload after admission.");
		try
		{
			await fixture.Partition.InsertAsync(Key(1), record, true, default);
		}
		finally
		{
			fixture.Store.AfterReadAdmission = null;
		}
		Assert.AreEqual(appends + 1, fixture.AppendAttempts);
		Assert.IsTrue(fixture.Store.TryGetValue(Key(1), out DataStorePartitionValue value));
		CollectionAssert.AreEqual(DataStoreBlobRecord.Serialize(record), value.GetFirstRow());
		Assert.IsTrue(value.LastLogWriteTimeUtc > DateTime.UtcNow.AddMinutes(-1));
		Assert.AreEqual(0, fixture.Store.GetAdmissionStatistics().ReservedEntries);
	}

	[TestMethod]
	public async Task ConcurrentColdLoadsWaitForSharedScratchWithoutReplayingAsync()
	{
		BlockMaintenanceBudget budget = new();
		IOptionsMonitor<DataStoreSettings> settings = Mock.Of<IOptionsMonitor<DataStoreSettings>>(options => options.CurrentValue == new DataStoreSettings());
		BlockPartitionStore first = new(settings, new(), budget), second = new(settings, new(), budget);
		int replays = 0;
		Task Replay(PartitionPayloadConsumer append)
		{
			replays++;
			append(Key(1), new byte[] { 1, 2, 3 }, 1000, true);
			return Task.CompletedTask;
		}
		using CancellationTokenSource cancellation = new();
		try
		{
			Task<long> firstLoad, secondLoad;
			using (BlockMaintenanceBudget.Lease held = budget.TryReserve(1)!)
			{
				firstLoad = first.BulkLoadPayloadsAsync<ReplayTestRecord>(Replay, token: cancellation.Token);
				secondLoad = second.BulkLoadPayloadsAsync<ReplayTestRecord>(Replay);
				Assert.AreEqual(2, budget.WaitingOperations);
				await cancellation.CancelAsync();
				await Assert.ThrowsAsync<OperationCanceledException>(() => firstLoad);
				Assert.IsFalse(secondLoad.IsCompleted);
				Assert.IsTrue(first.IsEmpty);
			}
			Assert.AreEqual(3L, await secondLoad.WaitAsync(TimeSpan.FromSeconds(5)));
			Assert.AreEqual(2, replays, "Waiting must not rebuild the replay arena.");
			Assert.IsTrue(second.TryGetValue(Key(1), out DataStorePartitionValue value));
			CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, value.GetFirstRow());
			Assert.AreEqual(0, budget.WaitingOperations);
			Assert.AreEqual((0L, 0L, 0), budget.Usage);
		}
		finally
		{
			first.Clear();
			second.Clear();
		}
	}

	[TestMethod]
	public async Task ConstructionWaitsForRetiredReadersAndRejectsImpossibleScratchAsync()
	{
		BlockMaintenanceBudget budget = new(100);
		budget.AddRetired(90);
		Task<BlockMaintenanceBudget.Lease> waiting = budget.ReserveAsync(20, default).AsTask();
		Assert.IsFalse(waiting.IsCompleted);
		budget.AddRetired(-90);
		using (BlockMaintenanceBudget.Lease lease = await waiting.WaitAsync(TimeSpan.FromSeconds(5)))
		{
			Assert.AreEqual((20L, 0L, 1), budget.Usage);
		}
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => budget.ReserveAsync(101, default).AsTask());
		Assert.AreEqual((0L, 0L, 0), budget.Usage);
		Assert.AreEqual(0, budget.WaitingOperations);
	}

	[TestMethod]
	public async Task FinalRecordSlotIsReservedBeforeDurableAppendAsync()
	{
		await using Fixture fixture = new(maxRecords: 1);
		TaskCompletionSource entered = Signal(), release = Signal();
		fixture.BeforeAppend = async () =>
		{
			entered.TrySetResult();
			await release.Task;
		};
		Task first = fixture.Partition.InsertAsync(Key(1), Record(1), true, default);
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
		try
		{
			await Assert.ThrowsExactlyAsync<PartitionCapacityException>(() => fixture.Partition.InsertAsync(Key(2), Record(2), true, default));
			Assert.AreEqual(1, fixture.AppendAttempts);
			Assert.AreEqual(0, fixture.Store.Count);
		}
		finally
		{
			release.TrySetResult();
		}
		await first;
		Assert.AreEqual(1, fixture.Store.Count);
		await fixture.Partition.InsertAsync(Key(1), Record(1), false, default);
		Assert.AreEqual(1, fixture.AppendAttempts);
	}

	[TestMethod]
	public async Task FailedAppendReleasesRecordAndPendingReservationsAsync()
	{
		await using Fixture fixture = new(maxRecords: 1);
		fixture.BeforeAppend = () => Task.FromException(new InvalidOperationException("append failure"));
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => fixture.Partition.InsertAsync(Key(1), Record(1), true, default));
		Assert.AreEqual((0L, 0), (fixture.Store.GetAdmissionStatistics().ReservedBytes, fixture.Store.GetAdmissionStatistics().ReservedEntries));
		Assert.AreEqual(0, fixture.Store.Count);
		fixture.BeforeAppend = null;
		await fixture.Partition.InsertAsync(Key(2), Record(2), true, default);
		Assert.AreEqual(1, fixture.Store.Count);
	}

	[TestMethod]
	public async Task PendingPressureRejectsBeforeAppendAndRetriesWithoutAnotherWriteAsync()
	{
		await using Fixture fixture = new(pendingEntries: 1);
		await fixture.Partition.InsertAsync(Key(1), Record(1), true, default);
		using (BlockMaintenanceBudget.Lease held = fixture.Coordinator.Budget.TryReserve(1)!)
		{
			await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.InsertAsync(Key(2), Record(2), true, default));
			Assert.AreEqual(1, fixture.AppendAttempts);
			await fixture.Coordinator.RunPassAsync(default);
			Assert.AreEqual(1, fixture.Store.GetStatistics().PendingEntries);
			Assert.IsTrue(fixture.Coordinator.PendingWork > 0);
		}
		await fixture.Coordinator.StartAsync(default);
		await EventuallyAsync(() => fixture.Store.GetStatistics().PendingEntries == 0);
		await fixture.Partition.InsertAsync(Key(2), Record(2), true, default);
		Assert.AreEqual(2, fixture.Store.Count);
		Assert.AreEqual(2, fixture.AppendAttempts);
	}

	[TestMethod]
	public async Task ReservationsBoundConcurrentUnpublishedPayloadsAsync()
	{
		await using Fixture fixture = new(pendingEntries: 1);
		TaskCompletionSource entered = Signal(), release = Signal();
		fixture.BeforeAppend = async () =>
		{
			entered.TrySetResult();
			await release.Task;
		};
		Task first = fixture.Partition.InsertAsync(Key(1), Record(1), true, default);
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
		try
		{
			await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.InsertAsync(Key(2), Record(2), true, default));
			Assert.AreEqual(1, fixture.Store.GetAdmissionStatistics().ReservedEntries);
			Assert.AreEqual(1, fixture.AppendAttempts);
		}
		finally
		{
			release.TrySetResult();
		}
		await first;
		Assert.AreEqual(0, fixture.Store.GetAdmissionStatistics().ReservedEntries);
	}

	[TestMethod]
	public async Task DropWaitsForAcceptedWriteAndDoesNotResurrectItAsync()
	{
		await using Fixture fixture = new();
		TaskCompletionSource entered = Signal(), release = Signal();
		fixture.BeforeAppend = async () =>
		{
			entered.TrySetResult();
			await release.Task;
		};
		Task write = fixture.Partition.InsertAsync(Key(1), Record(1), true, default);
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
		Task<long> drop = fixture.Partition.DropPartitionAsync(default);
		Assert.IsFalse(drop.IsCompleted);
		release.TrySetResult();
		await write;
		Assert.AreEqual(1L, await drop);
		Assert.AreEqual(0, fixture.Store.Count);
		Assert.AreEqual(0, fixture.Coordinator.PendingWork);
	}

	[TestMethod]
	public async Task OversizedPayloadUsesOneBlockWithoutPendingOrScratchLimitAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { TargetBlockBytes = 16, MaxPendingBytes = 8, MaxPendingEntries = 1 }, coordinator: fixture.Coordinator);
		try
		{
			byte[] bytes = new byte[128];
			using BlockPartitionStore.WriteReservation admission = store.ReserveWrite(Key(1), bytes);
			Assert.AreEqual(128L, admission.Publish(new(bytes, true)));
			Assert.AreEqual(0, store.GetStatistics().PendingEntries);
			Assert.AreEqual(1, store.GetStatistics().Blocks);
			Assert.AreEqual(0L, store.GetStatistics().FlushCopiedBytes);
			Assert.IsTrue(store.TryGetValue(Key(1), out DataStorePartitionValue value));
			CollectionAssert.AreEqual(bytes, value.GetFirstRow());
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	public async Task SlowCompactionPublishesWithoutRestartingAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { TargetBlockBytes = 128, MaxPendingBytes = 1024 }, coordinator: fixture.Coordinator);
		try
		{
			store.Upsert(Key(1), new(new byte[32], true), deferMerge: true);
			store.Upsert(Key(2), new(new byte[32], true), deferMerge: true);
			Assert.IsTrue(await store.ReclaimAsync(default));
			store.Remove(Key(1), deferMerge: true);
			using (BlockMaintenanceBudget.Lease held = fixture.Coordinator.Budget.TryReserve(1)!)
			{
				Assert.IsFalse(await store.ReclaimAsync(default));
			}
			int copies = 0;
			store.BeforeCompactionPublish = () =>
			{
				copies++;
				Thread.Sleep(250);
			};
			await fixture.Coordinator.RunPassAsync(default);
			Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes, "Elapsed work time must not discard a completed block copy.");
			Assert.AreEqual(1, copies);
			Assert.AreEqual((0L, 0L, 0), fixture.Coordinator.Budget.Usage);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	public async Task RetryTurnIsBoundedToOneBlockAndVisitsEveryStoreAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStoreOptions options = new() { TargetBlockBytes = 8, MaxBlockRecords = 1, MaxPendingBytes = 128, MaxPendingEntries = 16 };
		BlockPartitionStore first = new(fixture.Options, options, coordinator: fixture.Coordinator);
		BlockPartitionStore second = new(fixture.Options, options, coordinator: fixture.Coordinator);
		try
		{
			for (int i = 0; i < 3; i++)
			{
				first.Upsert(Key(i), new(new byte[8], true), deferMerge: true);
				second.Upsert(Key(i), new(new byte[8], true), deferMerge: true);
			}
			fixture.Settings.PartitionMergeMinEntries = fixture.Settings.PartitionMergeMaxEntries = 1;
			first.MergeIfDue();
			second.MergeIfDue();
			await fixture.Coordinator.RunPassAsync(default);
			Assert.AreEqual(2, first.GetStatistics().PendingEntries);
			Assert.AreEqual(2, second.GetStatistics().PendingEntries);
			await fixture.Coordinator.RunPassAsync(default);
			await fixture.Coordinator.RunPassAsync(default);
			Assert.AreEqual(0, fixture.Coordinator.PendingWork);
		}
		finally
		{
			first.Clear();
			second.Clear();
		}
	}

	[TestMethod]
	public void RetiredScratchCoverageIsChargedExactlyOnce()
	{
		BlockMaintenanceBudget budget = new(100);
		BlockMaintenanceBudget.Lease lease = budget.TryReserve(80)!;
		budget.AddRetired(30, lease);
		Assert.AreEqual((50L, 30L, 1), budget.Usage);
		budget.AddRetired(-30, lease);
		Assert.AreEqual((80L, 0L, 1), budget.Usage);
		budget.AddRetired(30, lease);
		lease.Dispose();
		Assert.AreEqual((0L, 30L, 0), budget.Usage);
		budget.AddRetired(-30, lease);
		Assert.AreEqual((0L, 0L, 0), budget.Usage);
	}

	[TestMethod]
	public async Task IncrementalReplayResumesAfterPressureWithoutAnotherAnnouncementAsync()
	{
		await using Fixture fixture = new(pendingEntries: 1);
		await fixture.Partition.EnsureHydrationAsync(default);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		for (int i = 0; i < 4; i++)
		{
			fixture.AddRemote(segment, Key(i), DataStoreBlobRecord.Serialize(Record(i)));
		}
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		Assert.AreEqual(1, fixture.Store.Count);
		Assert.AreEqual(0, fixture.AppendAttempts);
		await fixture.Coordinator.StartAsync(default);
		await EventuallyAsync(() => fixture.Store.Count == 4 && fixture.Coordinator.PendingWork == 0);
		for (int i = 0; i < 4; i++)
		{
			Assert.IsTrue(fixture.Store.TryGetValue(Key(i), out DataStorePartitionValue value));
			CollectionAssert.AreEqual(DataStoreBlobRecord.Serialize(Record(i)), value.GetFirstRow());
		}
	}

	[TestMethod]
	public async Task RepeatedKeysCannotLivelockAdmissionReplayAsync()
	{
		await using Fixture fixture = new(pendingEntries: 2);
		await fixture.Partition.EnsureHydrationAsync(default);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		foreach ((int key, int value) in new[] { (1, 1), (2, 2), (1, 3), (2, 4), (3, 5) })
		{
			fixture.AddRemote(segment, Key(key), DataStoreBlobRecord.Serialize(Record(value)));
		}
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		for (int attempt = 0; attempt < 12 && fixture.Coordinator.PendingWork != 0; attempt++)
		{
			Assert.IsTrue(await fixture.Store.DrainAsync());
			await Task.Delay(15);
			await fixture.Coordinator.RunPassAsync(default);
		}
		Assert.AreEqual(0, fixture.Coordinator.PendingWork, "Replay kept reapplying the same prefix after packing freed capacity.");
		foreach ((int key, int value) in new[] { (1, 3), (2, 4), (3, 5) })
		{
			Assert.IsTrue(fixture.Store.TryGetValue(Key(key), out DataStorePartitionValue actual));
			CollectionAssert.AreEqual(DataStoreBlobRecord.Serialize(Record(value)), actual.GetFirstRow());
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task AdmissionRecoveryRestoresAuthoritativeMissesUnlessSegmentWasSkippedAsync(bool skipped)
	{
		await using Fixture fixture = new(pendingEntries: 1);
		await fixture.Partition.EnsureHydrationAsync(default);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.AddRemote(segment, Key(1), DataStoreBlobRecord.Serialize(Record(1)));
		fixture.AddRemote(segment, Key(2), DataStoreBlobRecord.Serialize(Record(2)));
		fixture.SkipSegment = skipped;
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		Assert.IsTrue(fixture.Partition.IsDegraded);
		await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => fixture.Partition.FindAsync(Key(99), false, true, default));
		await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => fixture.Partition.EnsureRefreshAsync(Key(99), default));
		fixture.SkipSegment = false;
		await fixture.Coordinator.StartAsync(default);
		await EventuallyAsync(() => fixture.Store.Count == 2 && fixture.Coordinator.PendingWork == 0);
		Assert.AreEqual(skipped, fixture.Partition.IsDegraded);
		if (skipped)
		{
			await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => fixture.Partition.FindAsync(Key(99), false, true, default));
			await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => fixture.Partition.EnsureRefreshAsync(Key(99), default));
		}
		else
		{
			Assert.IsNull(await fixture.Partition.FindAsync(Key(99), false, true, default));
			await fixture.Partition.EnsureRefreshAsync(Key(99), default);
		}
	}

	[TestMethod]
	public async Task RetryDeferredIntoRebuildRemainsIncompleteUntilItRunsAsync()
	{
		await using Fixture fixture = new(pendingEntries: 1);
		fixture.Settings.DiskBackedRebuild.Enabled = false;
		await fixture.Partition.EnsureHydrationAsync(default);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.AddRemote(segment, Key(1), DataStoreBlobRecord.Serialize(Record(1)));
		fixture.AddRemote(segment, Key(2), DataStoreBlobRecord.Serialize(Record(2)));
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		await fixture.Partition.RunGarbageCollectionAsync(default);
		TaskCompletionSource captured = Signal(), release = Signal();
		fixture.BeforeReplay = async () =>
		{
			fixture.BeforeReplay = null;
			captured.TrySetResult();
			await release.Task;
		};
		Task<bool> rebuild = fixture.Partition.RebuildIfPendingAsync(default);
		try
		{
			await captured.Task.WaitAsync(TimeSpan.FromSeconds(5));
			await fixture.Coordinator.RunPassAsync(default);
			Assert.IsTrue(fixture.Coordinator.PendingWork > 0);
			Assert.IsTrue(fixture.Partition.IsDegraded);
			await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => fixture.Partition.FindAsync(Key(99), false, true, default));
		}
		finally
		{
			release.TrySetResult();
		}
		Assert.IsTrue(await rebuild.WaitAsync(TimeSpan.FromSeconds(5)));
		await fixture.Coordinator.StartAsync(default);
		await EventuallyAsync(() => fixture.Store.Count == 2 && fixture.Coordinator.PendingWork == 0);
		Assert.IsFalse(fixture.Partition.IsDegraded);
		Assert.IsNull(await fixture.Partition.FindAsync(Key(99), false, true, default));
	}

	[TestMethod]
	public async Task SlowSegmentRetryProgressesBeyondTheMaintenanceTimeSliceAsync()
	{
		await using Fixture fixture = new(pendingEntries: 1, turnDuration: TimeSpan.FromMilliseconds(5));
		await fixture.Partition.EnsureHydrationAsync(default);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.AddRemote(segment, Key(1), DataStoreBlobRecord.Serialize(Record(1)));
		fixture.AddRemote(segment, Key(2), DataStoreBlobRecord.Serialize(Record(2)));
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		fixture.BeforeReplay = () => Task.Delay(50);
		await fixture.Coordinator.StartAsync(default);
		await EventuallyAsync(() => fixture.Store.Count == 2 && fixture.Coordinator.PendingWork == 0);
		Assert.IsTrue(fixture.Store.TryGetValue(Key(2), out _));
	}

	[TestMethod]
	public async Task ReplayDoesNotBlockPackingAndShutdownJoinsReplayAfterDeadlineAsync()
	{
		await using Fixture fixture = new();
		TaskCompletionSource entered = Signal(), release = Signal(), packed = Signal();
		fixture.Coordinator.ScheduleReplay(new object(), async token =>
		{
			entered.TrySetResult();
			await release.Task; // Deliberately ignore cancellation to prove shutdown joins executing work.
			return BlockRetryOutcome.Complete;
		}, "Blob");
		await fixture.Coordinator.StartAsync(default);
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
		try
		{
			fixture.Coordinator.SchedulePacking(new object(), token =>
			{
				packed.TrySetResult();
				return Task.FromResult(BlockRetryOutcome.Complete);
			}, false, "Ref");
			await packed.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Task stop = fixture.Coordinator.StopAsync(new CancellationToken(canceled: true));
			Assert.IsFalse(stop.IsCompleted);
			release.TrySetResult();
			await stop.WaitAsync(TimeSpan.FromSeconds(5));
		}
		finally
		{
			release.TrySetResult();
		}
	}

	[TestMethod]
	public async Task RebuildPublicationWaitsForAdmittedAppendAsync()
	{
		await using Fixture fixture = new();
		fixture.Settings.DiskBackedRebuild.Enabled = false;
		await fixture.Partition.EnsureHydrationAsync(default);
		BlockPartitionStore original = fixture.Store;
		TaskCompletionSource entered = Signal(), release = Signal();
		fixture.BeforeAppend = async () =>
		{
			entered.TrySetResult();
			await release.Task;
		};
		Task write = fixture.Partition.InsertAsync(Key(1), Record(1), true, default);
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
		await fixture.Partition.RunGarbageCollectionAsync(default);
		Task<bool> rebuild = fixture.Partition.RebuildIfPendingAsync(default);
		try
		{
			Assert.IsFalse(rebuild.IsCompleted);
			Assert.AreSame(original, fixture.Store);
		}
		finally
		{
			release.TrySetResult();
		}
		await write;
		Assert.IsTrue(await rebuild);
		Assert.AreNotSame(original, fixture.Store);
		Assert.IsTrue(fixture.Store.TryGetValue(Key(1), out _));
		Assert.AreEqual(0L, original.GetAdmissionStatistics().ReservedBytes);
	}

	[TestMethod]
	public async Task StalledReaderYieldsRetryTurnAndShutdownReleasesScratchAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStoreOptions options = new() { TargetBlockBytes = 8, MaxPendingBytes = 128, HandoffToReaders = true };
		BlockPartitionStore first = new(fixture.Options, options, coordinator: fixture.Coordinator);
		BlockPartitionStore second = new(fixture.Options, options, coordinator: fixture.Coordinator);
		first.Upsert(Key(1), new(new byte[8], true), deferMerge: true);
		second.Upsert(Key(2), new(new byte[8], true), deferMerge: true);
		using ManualResetEventSlim release = new();
		TaskCompletionSource entered = Signal();
		first.AfterReadAdmission = () =>
		{
			entered.TrySetResult();
			release.Wait();
		};
		Task reader = Task.Run(() => first.TryGetValue(Key(1), out _));
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(5));
		try
		{
			fixture.Settings.PartitionMergeMinEntries = fixture.Settings.PartitionMergeMaxEntries = 1;
			first.MergeIfDue();
			second.MergeIfDue();
			await fixture.Coordinator.RunPassAsync(default);
			Assert.AreEqual(0, second.GetStatistics().PendingEntries);
			Assert.IsTrue(fixture.Coordinator.PendingWork > 0);
			Assert.AreEqual((0L, 0L, 0), fixture.Coordinator.Budget.Usage);
			await fixture.Coordinator.StartAsync(default);
			await fixture.Coordinator.StopAsync(default);
			Assert.AreEqual((0L, 0L, 0), fixture.Coordinator.Budget.Usage);
		}
		finally
		{
			release.Set();
			await reader;
			first.Clear();
			second.Clear();
		}
	}

	[TestMethod]
	public void InvalidSettingsRejectBeforeStoreConstruction()
	{
		DataStoreSettings settings = new() { BlockPartitions = new() { Enabled = true } };
		settings.BlockPartitions.PendingEntries = 0;
		Assert.ThrowsExactly<ArgumentException>(() => PartitionStoreSelection.Resolve(settings, false));
		settings.BlockPartitions.PendingEntries = 1;
		settings.BlockPartitions.MaintenanceBytes = 1;
		Assert.ThrowsExactly<ArgumentException>(() => PartitionStoreSelection.Resolve(settings, false));
	}

	[TestMethod]
	[DataRow(1, 64, "pending entry limit")]
	[DataRow(10, 12, "pending byte limit")]
	[DataRow(1, 12, "pending entry and byte limits")]
	public async Task PendingPressureIdentifiesLimitsAndAccountsForReservationsAsync(int maxEntries, int maxBytes, string expectedLimits)
	{
		await using Fixture fixture = new();
		foreach (string path in new[] { "reserved", "published", "upsert" })
		{
			BlockPartitionStore store = new(fixture.Options, new() { MaxPendingBytes = maxBytes, MaxPendingEntries = maxEntries, TargetBlockBytes = 32 }, coordinator: fixture.Coordinator);
			try
			{
				byte[] payload = new byte[8];
				using BlockPartitionStore.WriteReservation first = store.ReserveWrite(Key(1), payload);
				bool reserved = path == "reserved";
				if (!reserved)
				{
					first.Publish(new(payload, true));
				}
				PartitionAdmissionException exception = path == "upsert"
					? Assert.ThrowsExactly<PartitionAdmissionException>(() => store.Upsert(Key(2), new(payload, true), deferMerge: true))
					: Assert.ThrowsExactly<PartitionAdmissionException>(() => store.ReserveWrite(Key(2), payload));
				Assert.AreEqual($"Block partition {expectedLimits} would be exceeded (entries: {(reserved ? 0 : 1)} pending, {(reserved ? 1 : 0)} reserved, 1 additional, limit {maxEntries}; bytes: {(reserved ? 0 : 8)} pending, {(reserved ? 8 : 0)} reserved, 8 additional, limit {maxBytes}); retry after packing makes progress.", exception.Message, path);
				Assert.IsFalse(store.TryGetValue(Key(2), out _), "Rejection must not publish the record.");
				Assert.AreEqual(reserved ? 1 : 0, store.GetAdmissionStatistics().ReservedEntries, "Rejection must not reserve another entry.");
			}
			finally
			{
				store.Clear();
			}
		}
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task PendingAndOversizedReservationsMakeProgressIndependentlyAsync(bool directFirst, bool publishDirectFirst)
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { MaxPendingBytes = 16, MaxPendingEntries = 2, TargetBlockBytes = 32 }, coordinator: fixture.Coordinator);
		try
		{
			byte[] first = new byte[12];
			using (BlockPartitionStore.WriteReservation admission = store.ReserveWrite(Key(1), first))
			{
				Assert.ThrowsExactly<PartitionAdmissionException>(() => store.ReserveWrite(Key(2), new byte[8]));
				admission.Publish(new(first, true));
			}
			Assert.AreEqual(12L, store.GetStatistics().PendingBytes);
			byte[] ordinary = new byte[4], large = new byte[64];
			using BlockPartitionStore.WriteReservation earlier = directFirst ? store.ReserveWrite(Key(2), large) : store.ReserveWrite(Key(3), ordinary);
			using BlockPartitionStore.WriteReservation later = directFirst ? store.ReserveWrite(Key(3), ordinary) : store.ReserveWrite(Key(2), large);
			BlockPartitionStore.WriteReservation oversized = directFirst ? earlier : later;
			BlockPartitionStore.WriteReservation small = directFirst ? later : earlier;
			Assert.AreEqual(68L, store.GetAdmissionStatistics().ReservedBytes);
			Assert.ThrowsExactly<PartitionAdmissionException>(() => store.ReserveWrite(Key(4), large));
			Assert.ThrowsExactly<PartitionAdmissionException>(() => store.ReserveWrite(Key(4), ordinary));
			if (publishDirectFirst)
			{
				oversized.Publish(new(large, true));
				small.Publish(new(ordinary, true));
			}
			else
			{
				small.Publish(new(ordinary, true));
				oversized.Publish(new(large, true));
			}
			// The ordinary buffer stays full through successive oversized publications.
			for (int i = 4; i < 8; i++)
			{
				using BlockPartitionStore.WriteReservation next = store.ReserveWrite(Key(i), large);
				next.Publish(new(large, true));
			}
			Assert.AreEqual(16L, store.GetStatistics().PendingBytes);
			Assert.AreEqual(2, store.GetStatistics().PendingEntries);
			Assert.AreEqual(7, store.Count);
			Assert.IsTrue(store.TryGetValue(Key(2), out DataStorePartitionValue value));
			CollectionAssert.AreEqual(large, value.GetFirstRow());
			Assert.AreEqual(0L, store.GetAdmissionStatistics().ReservedBytes);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	public async Task OversizedReservationsRespectRetiredPressureAndGenerationAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { MaxPendingBytes = 16 }, coordinator: fixture.Coordinator);
		try
		{
			using BlockPartitionStore.WriteReservation stale = store.ReserveWrite(Key(1), new byte[64]);
			store.Clear();
			using (BlockPartitionStore.WriteReservation current = store.ReserveWrite(Key(2), new byte[64]))
			{
				stale.Dispose();
				Assert.AreEqual(64L, store.GetAdmissionStatistics().ReservedBytes);
				PartitionAdmissionException exception = Assert.ThrowsExactly<PartitionAdmissionException>(() => store.ReserveWrite(Key(3), new byte[64]));
				Assert.AreEqual("Block partition oversized write admission is blocked by an existing oversized write reservation (64 bytes reserved); retry after that write completes.", exception.Message);
			}
			fixture.Coordinator.Budget.AddRetired(fixture.Coordinator.Budget.MaxBytes);
			try
			{
				PartitionAdmissionException exception = Assert.ThrowsExactly<PartitionAdmissionException>(() => store.ReserveWrite(Key(3), new byte[64]));
				Assert.AreEqual($"Block partition oversized write admission is blocked by reader-retained storage ({fixture.Coordinator.Budget.MaxBytes} bytes retained, maintenance limit {fixture.Coordinator.Budget.MaxBytes} bytes); retry after readers release storage.", exception.Message);
				using BlockPartitionStore.WriteReservation small = store.ReserveWrite(Key(3), new byte[4]);
				Assert.AreEqual(4L, store.GetAdmissionStatistics().ReservedBytes);
			}
			finally
			{
				fixture.Coordinator.Budget.AddRetired(-fixture.Coordinator.Budget.MaxBytes);
			}
			using (BlockPartitionStore.WriteReservation next = store.ReserveWrite(Key(3), new byte[64]))
			{
				Assert.AreEqual(64L, store.GetAdmissionStatistics().ReservedBytes);
			}
			Assert.AreEqual(0L, store.GetAdmissionStatistics().ReservedBytes);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	public async Task TelemetryAggregatesStoreDataAndPublishesRetiredOnceAsync()
	{
		await using Fixture fixture = new();
		Dictionary<string, List<(long Value, KeyValuePair<string, object?>[] Tags)>> samples = new();
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, current) =>
		{
			if (ReferenceEquals(instrument.Meter, typeof(BlockMaintenanceService).GetField("_meter", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(fixture.Coordinator)) && instrument.Name.StartsWith("datastore.block.", StringComparison.Ordinal))
			{
				current.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((instrument, value, tags, _) =>
		{
			if (!samples.TryGetValue(instrument.Name, out List<(long, KeyValuePair<string, object?>[])>? values))
			{
				values = new();
				samples.Add(instrument.Name, values);
			}
			values.Add((value, tags.ToArray()));
		});
		listener.Start();
		BlockPartitionStoreOptions options = new() { Table = "Ref", MaxPendingBytes = 128 };
		BlockPartitionStore first = new(fixture.Options, options, coordinator: fixture.Coordinator);
		BlockPartitionStore second = new(fixture.Options, options, coordinator: fixture.Coordinator);
		first.Upsert(Key(1), new(new byte[8], true), deferMerge: true);
		second.Upsert(Key(2), new(new byte[12], true), deferMerge: true);
		fixture.Coordinator.Budget.AddRetired(123);
		try
		{
			listener.RecordObservableInstruments();
			Assert.AreEqual(1, samples["datastore.block.retired"].Count);
			Assert.AreEqual(123L, samples["datastore.block.retired"][0].Value);
			Assert.AreEqual(20L, samples["datastore.block.pending.bytes"].Single(x => x.Tags.Any(t => Equals(t.Value, "Ref"))).Value);
			Assert.IsFalse(samples.Values.SelectMany(x => x).SelectMany(x => x.Tags).Any(t => t.Key.Contains("prefix", StringComparison.Ordinal) || t.Key.Contains("keyspace", StringComparison.Ordinal)));
		}
		finally
		{
			fixture.Coordinator.Budget.AddRetired(-123);
			first.Clear();
			second.Clear();
		}
	}

	[TestMethod]
	public async Task DeniedScheduledReclamationRetriesWithoutNewWritesAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { TargetBlockBytes = 32, MaxPendingBytes = 128 }, coordinator: fixture.Coordinator);
		try
		{
			for (int i = 0; i < 3; i++)
			{
				store.Upsert(Key(i), new(new byte[8], true), deferMerge: true);
			}
			Assert.IsTrue(await store.ReclaimAsync(default));
			store.Remove(Key(0), deferMerge: true);
			using (BlockMaintenanceBudget.Lease held = fixture.Coordinator.Budget.TryReserve(1)!)
			{
				Assert.IsFalse(await store.ReclaimAsync(default));
			}
			await fixture.Coordinator.StartAsync(default);
			await EventuallyAsync(() => fixture.Coordinator.PendingWork == 0);
			Assert.AreEqual(1L, store.GetStatistics().CompactionCount);
			Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
			Assert.AreEqual(2, store.Count);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	public async Task MetadataForOversizedValueRemainsAdmissibleUnderPressureAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { TargetBlockBytes = 16, MaxPendingBytes = 8 }, coordinator: fixture.Coordinator);
		try
		{
			byte[] payload = new byte[128];
			store.Upsert(Key(1), new(payload, true));
			store.Upsert(Key(2), new(new byte[4], true), deferMerge: true);
			using (BlockPartitionStore.WriteReservation admission = store.ReserveWrite(Key(1), payload))
			{
				admission.Publish(new(payload, false));
			}
			Assert.IsTrue(store.TryGetValue(Key(1), out DataStorePartitionValue value));
			Assert.IsFalse(value.IsFinalized);
			Assert.AreEqual(1, store.GetStatistics().PendingEntries);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	public async Task AnnouncementDuringRetryCannotBeClearedWithTheSameSegmentAsync()
	{
		await using Fixture fixture = new(pendingEntries: 1, turnDuration: TimeSpan.FromSeconds(5));
		await fixture.Partition.EnsureHydrationAsync(default);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.AddRemote(segment, Key(1), DataStoreBlobRecord.Serialize(Record(1)));
		fixture.AddRemote(segment, Key(2), DataStoreBlobRecord.Serialize(Record(2)));
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		Assert.IsTrue(await fixture.Store.ReclaimAsync(default));
		TaskCompletionSource captured = Signal(), release = Signal();
		int replays = 0;
		fixture.BeforeReplay = async () =>
		{
			if (Interlocked.Increment(ref replays) == 1)
			{
				captured.TrySetResult();
				await release.Task;
			}
		};
		Task pass = fixture.Coordinator.RunPassAsync(default);
		Task announcement = Task.CompletedTask;
		try
		{
			await captured.Task.WaitAsync(TimeSpan.FromSeconds(5));
			fixture.AddRemote(segment, Key(3), DataStoreBlobRecord.Serialize(Record(3)));
			announcement = fixture.Partition.IncrementallyHydrateAsync(segment, default);
			Assert.IsFalse(announcement.IsCompleted, "The arrival must wait for the captured replay batch.");
		}
		finally
		{
			release.TrySetResult();
		}
		await pass.WaitAsync(TimeSpan.FromSeconds(5));
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => announcement.WaitAsync(TimeSpan.FromSeconds(5)));
		Assert.AreEqual(2, fixture.Store.Count);
		Assert.IsTrue(fixture.Partition.IsDegraded, "A newer admission failure must survive the earlier retry's completion.");
		await fixture.Coordinator.StartAsync(default);
		await EventuallyAsync(() => fixture.Store.Count == 3 && fixture.Coordinator.PendingWork == 0);
		Assert.IsFalse(fixture.Partition.IsDegraded);
	}

	[TestMethod]
	public async Task FailedCallbackDoesNotAppendAndCanRetryAsync()
	{
		await using Fixture fixture = new(maxRecords: 1);
		int attempts = 0;
		fixture.OnWritten = () => ++attempts == 1 ? Task.FromException(new InvalidOperationException("callback failure")) : Task.CompletedTask;
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => fixture.Partition.InsertAsync(Key(1), Record(1), true, default));
		Assert.AreEqual(0, fixture.Store.Count);
		Assert.AreEqual(0, fixture.AppendAttempts);
		// Replay must not recover a write whose dependency callback failed.
		await fixture.Partition.IncrementallyHydrateAsync(DataStoreSegmentId.NewId(), default);
		await fixture.Partition.InsertAsync(Key(1), Record(1), true, default);
		Assert.AreEqual(2, attempts);
		Assert.AreEqual(1, fixture.AppendAttempts);
		Assert.IsTrue(fixture.Store.TryGetValue(Key(1), out DataStorePartitionValue complete));
		Assert.IsTrue(complete.LastLogWriteTimeUtc > DateTime.UtcNow.AddMinutes(-1));
		await fixture.Partition.InsertAsync(Key(1), Record(1), true, default);
		Assert.AreEqual(2, attempts, "A successful identical retry must still suppress redundant dependency work.");
		Assert.AreEqual(1, fixture.AppendAttempts);
		await Assert.ThrowsExactlyAsync<PartitionCapacityException>(() => fixture.Partition.InsertAsync(Key(2), Record(2), true, default));
	}

	[TestMethod]
	public async Task ReadRefreshPropagatesAdmissionPressureAndCanRetryAsync()
	{
		await using Fixture fixture = new();
		await fixture.Partition.EnsureHydrationAsync(default);
		byte[] payload = DataStoreBlobRecord.Serialize(Record(1));
		fixture.Store.Upsert(Key(1), new(payload, true, DateTime.UtcNow.AddDays(-8)));
		fixture.OnWritten = () => Task.FromException(new PartitionAdmissionException("pending storage"));
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.FindAsync(Key(1), false, false, default));
		Assert.IsTrue(fixture.Store.TryGetValue(Key(1), out DataStorePartitionValue retained));
		CollectionAssert.AreEqual(payload, retained.GetFirstRow());
		Assert.AreEqual(0, fixture.AppendAttempts, "Dependency admission failure must not append a refresh.");
		fixture.OnWritten = null;
		DataStorePartitionValue? retried = await fixture.Partition.FindAsync(Key(1), false, false, default);
		Assert.IsTrue(retried.HasValue);
		CollectionAssert.AreEqual(payload, retried.Value.GetFirstRow());
		Assert.AreEqual(1, fixture.AppendAttempts, "The failed refresh must remain due for retry.");
	}

	[TestMethod]
	public async Task DehydrationDiscardsQueuedAdmissionReplayAsync()
	{
		await using Fixture fixture = new(pendingEntries: 1);
		await fixture.Partition.EnsureHydrationAsync(default);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.AddRemote(segment, Key(1), DataStoreBlobRecord.Serialize(Record(1)));
		fixture.AddRemote(segment, Key(2), DataStoreBlobRecord.Serialize(Record(2)));
		await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		Assert.IsTrue(fixture.Partition.IsDegraded);
		Assert.IsTrue(await fixture.Partition.TryDehydrateIfIdleAsync(TimeSpan.Zero, default));
		await fixture.Coordinator.RunPassAsync(default);
		Assert.IsFalse(fixture.Partition.IsHydrated, "A discarded replay must not reload an evicted partition.");
		Assert.AreEqual(0, fixture.Coordinator.PendingWork);
		await fixture.Partition.EnsureHydrationAsync(default);
		Assert.AreEqual(2, fixture.Store.Count);
		Assert.IsFalse(fixture.Partition.IsDegraded);
	}

	[TestMethod]
	public async Task CompletedTurnRunsNewlyScheduledWorkImmediatelyAsync()
	{
		await using Fixture fixture = new();
		using BlockMaintenanceService coordinator = new(fixture.Options, NullLogger<BlockMaintenanceService>.Instance) { RetryInterval = TimeSpan.FromHours(1) };
		object owner = new();
		int calls = 0;
		Task<BlockRetryOutcome> Run(CancellationToken token)
		{
			if (++calls == 1)
			{
				coordinator.SchedulePacking(owner, Run, true, "Blob");
			}
			return Task.FromResult(BlockRetryOutcome.Complete);
		}
		coordinator.SchedulePacking(owner, Run, true, "Blob");
		await coordinator.RunPassAsync(default);
		await coordinator.RunPassAsync(default);
		Assert.AreEqual(2, calls);
		Assert.AreEqual(0, coordinator.PendingWork);
	}

	[TestMethod]
	public async Task ForgottenSnapshotWorkIsNotExecutedAsync()
	{
		await using Fixture fixture = new();
		object first = new(), second = new();
		int calls = 0;
		fixture.Coordinator.SchedulePacking(first, token =>
		{
			fixture.Coordinator.Forget(second);
			return Task.FromResult(BlockRetryOutcome.Complete);
		}, true, "Blob");
		fixture.Coordinator.SchedulePacking(second, token =>
		{
			calls++;
			return Task.FromResult(BlockRetryOutcome.Complete);
		}, true, "Blob");
		await fixture.Coordinator.RunPassAsync(default);
		Assert.AreEqual(0, calls);
		Assert.AreEqual(0, fixture.Coordinator.PendingWork);
	}

	[TestMethod]
	[DataRow(false, 0)]
	[DataRow(true, 0)]
	[DataRow(false, 1)]
	[DataRow(true, 1)]
	[DataRow(false, 2048)]
	[DataRow(true, 2048)]
	public async Task BulkLoadCannotInvalidateDurableWriteAdmissionAsync(bool reserveDuringLoad, int payloadSize)
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = fixture.Store;
		byte[]? bytes = payloadSize == 0 ? null : new byte[payloadSize];
		BlockPartitionStore.WriteReservation? admission = null;
		try
		{
			if (reserveDuringLoad)
			{
				store.BeforeBulkPublish = () => admission = store.ReserveWrite(Key(1), bytes);
			}
			else
			{
				admission = store.ReserveWrite(Key(1), bytes);
			}
			await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => store.BulkLoadPayloadsAsync<ReplayTestRecord>(append =>
			{
				append(Key(2), new byte[] { 2 }, 1, true);
				return Task.CompletedTask;
			}));
			Assert.AreEqual((long)payloadSize, admission!.Value.Publish(bytes == null ? null : new(bytes, true)));
			Assert.AreEqual(0L, store.GetAdmissionStatistics().ReservedBytes);
			Assert.AreEqual(bytes == null ? 0 : 1, store.Count);
			Assert.AreEqual(bytes != null, store.TryGetValue(Key(1), out _));
			Assert.IsFalse(store.TryGetValue(Key(2), out _));
		}
		finally
		{
			admission?.Dispose();
			store.BeforeBulkPublish = null;
		}
	}

	[TestMethod]
	public async Task ReleasedAbsentDeleteDoesNotBlockLaterBulkLoadAsync()
	{
		await using Fixture fixture = new();
		using BlockPartitionStore.WriteReservation stale = fixture.Store.ReserveWrite(Key(1), null);
		fixture.Store.Clear();
		BlockPartitionStore.WriteReservation current = fixture.Store.ReserveWrite(Key(1), null);
		stale.Dispose();
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => fixture.Store.BulkLoadPayloadsAsync<ReplayTestRecord>(_ => Task.CompletedTask));
		current.Dispose();
		current.Dispose();
		Assert.AreEqual(1L, await fixture.Store.BulkLoadPayloadsAsync<ReplayTestRecord>(append =>
		{
			append(Key(2), new byte[] { 2 }, 1, true);
			return Task.CompletedTask;
		}));
		Assert.IsTrue(fixture.Store.TryGetValue(Key(2), out _));
	}

	[TestMethod]
	public async Task LaterReclamationIncludesBlocksPackedAfterEarlierDenialAsync()
	{
		await using Fixture fixture = new();
		BlockPartitionStore store = new(fixture.Options, new() { TargetBlockBytes = 16, MaxBlockRecords = 2, MaxPendingBytes = 128 }, coordinator: fixture.Coordinator);
		try
		{
			store.Upsert(Key(1), new(new byte[8], true), deferMerge: true);
			store.Upsert(Key(2), new(new byte[8], true), deferMerge: true);
			Assert.IsTrue(await store.ReclaimAsync(default));
			store.Remove(Key(1), deferMerge: true);
			using (BlockMaintenanceBudget.Lease held = fixture.Coordinator.Budget.TryReserve(1)!)
			{
				Assert.IsFalse(await store.ReclaimAsync(default));
			}
			Assert.IsTrue(await store.TryPackPendingAsync(default));
			store.Upsert(Key(3), new(new byte[8], true), deferMerge: true);
			store.Upsert(Key(4), new(new byte[8], true), deferMerge: true);
			while (store.GetStatistics().PendingEntries != 0)
			{
				Assert.IsTrue(await store.TryPackPendingAsync(default));
			}
			store.Remove(Key(3), deferMerge: true);
			using (BlockMaintenanceBudget.Lease held = fixture.Coordinator.Budget.TryReserve(1)!)
			{
				Assert.IsFalse(await store.ReclaimAsync(default));
			}
			await fixture.Coordinator.StartAsync(default);
			await EventuallyAsync(() => fixture.Coordinator.PendingWork == 0);
			Assert.AreEqual(0L, store.GetStatistics().ObsoletePayloadBytes);
			Assert.AreEqual(2, store.Count);
			Assert.IsTrue(store.TryGetValue(Key(2), out _));
			Assert.IsTrue(store.TryGetValue(Key(4), out _));
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task OperationMetricsRetainTriggerCapturedBeforePublicationAsync(bool compact)
	{
		await using Fixture fixture = new();
		string table = Guid.NewGuid().ToString();
		BlockPartitionStore store = new(fixture.Options, new() { Table = table, TargetBlockBytes = 128, MaxPendingEntries = 2 }, coordinator: fixture.Coordinator);
		List<string> triggers = new();
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, meterListener) =>
		{
			if (instrument.Name == "jupiter.datastore.block.copied_bytes")
			{
				meterListener.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<long>((instrument, value, tags, _) =>
		{
			Dictionary<string, object?> fields = tags.ToArray().ToDictionary(pair => pair.Key, pair => pair.Value);
			if (Equals(fields["datastore.table_type"], table) && Equals(fields["operation"], compact ? "compaction" : "flush"))
			{
				triggers.Add((string)fields["trigger"]!);
			}
		});
		listener.Start();
		try
		{
			store.Upsert(Key(1), new(new byte[8], true), deferMerge: true);
			store.Upsert(Key(2), new(new byte[8], true), deferMerge: true);
			Action pressure = () => Assert.ThrowsExactly<PartitionAdmissionException>(() => store.ReserveWrite(Key(5), new byte[8]));
			if (compact)
			{
				Assert.IsTrue(await store.ReclaimAsync(default));
				store.Remove(Key(1), deferMerge: true);
				store.BeforeCompactionPublish = () =>
				{
					store.Upsert(Key(3), new(new byte[8], true), deferMerge: true);
					store.Upsert(Key(4), new(new byte[8], true), deferMerge: true);
					pressure();
				};
			}
			else
			{
				store.BeforeFlushPublish = pressure;
			}
			Assert.IsTrue(await store.ReclaimAsync(default));
			CollectionAssert.AreEqual(new[] { "schedule" }, triggers);
		}
		finally
		{
			store.Clear();
		}
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task OrdinaryReplayRestoresCompletenessAfterAdmissionFailureAsync(bool coordinated, bool skipped)
	{
		await using Fixture fixture = new(pendingEntries: 1, coordinated: coordinated);
		await fixture.Partition.EnsureHydrationAsync(default);
		DataStoreSegmentId segment = DataStoreSegmentId.NewId();
		fixture.AddRemote(segment, Key(1), DataStoreBlobRecord.Serialize(Record(1)));
		fixture.AddRemote(segment, Key(2), DataStoreBlobRecord.Serialize(Record(2)));
		fixture.SkipSegment = skipped;
		using (BlockMaintenanceBudget.Lease held = fixture.Coordinator.Budget.TryReserve(1)!)
		{
			await Assert.ThrowsExactlyAsync<PartitionAdmissionException>(() => fixture.Partition.IncrementallyHydrateAsync(segment, default));
		}
		Assert.IsTrue(fixture.Partition.IsDegraded);
		Assert.IsTrue(await fixture.Store.ReclaimAsync(default));
		fixture.SkipSegment = false;
		await fixture.Partition.IncrementallyHydrateAsync(segment, default);
		Assert.AreEqual(2, fixture.Store.Count);
		Assert.AreEqual(skipped, fixture.Partition.IsDegraded);
		if (skipped)
		{
			await Assert.ThrowsExactlyAsync<PartitionStateIncompleteException>(() => fixture.Partition.FindAsync(Key(99), false, true, default));
		}
		else
		{
			Assert.IsNull(await fixture.Partition.FindAsync(Key(99), false, true, default));
		}
	}

	[TestMethod]
	public async Task CallbackFailureSurvivesInvalidatedReservationAsync()
	{
		await using Fixture fixture = new();
		InvalidOperationException callbackFailure = new("callback failure");
		fixture.OnWritten = () =>
		{
			fixture.Store.Clear();
			return Task.FromException(callbackFailure);
		};
		Exception error = await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => fixture.Partition.InsertAsync(Key(1), Record(1), true, default));
		Assert.AreSame(callbackFailure, error);
		Assert.AreEqual(0, fixture.AppendAttempts);
	}

	[TestMethod]
	[DataRow(false, true)]
	[DataRow(true, false)]
	public async Task SelectedBlockAlwaysHasRunningMaintenanceAsync(bool enabled, bool compact)
	{
		DataStoreSettings settings = new() { Enabled = enabled, CompactPartitionsEnabled = compact, BlockPartitions = new() { Enabled = true }, PartitionMergeMinEntries = 1, PartitionMergeMaxEntries = 1 };
		IOptionsMonitor<DataStoreSettings> options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == settings);
		using BlockMaintenanceService coordinator = new(options, NullLogger<BlockMaintenanceService>.Instance) { RetryInterval = TimeSpan.FromMilliseconds(10) };
		PartitionStoreSelection selection = PartitionStoreSelection.Resolve(settings, hasSortKey: false, compactEnabled: true);
		Assert.AreEqual(PartitionStoreEngine.Block, selection.Engine);
		BlockPartitionStore store = new(options, selection.BlockOptions, coordinator: coordinator);
		try
		{
			await coordinator.StartAsync(default);
			store.Upsert(Key(1), new(new byte[] { 1 }, true));
			await EventuallyAsync(() => store.GetStatistics().PendingEntries == 0);
			Assert.IsTrue(store.TryGetValue(Key(1), out _));
		}
		finally
		{
			await coordinator.StopAsync(default);
			store.Clear();
		}
	}

	private static async Task EventuallyAsync(Func<bool> condition, [CallerArgumentExpression(nameof(condition))] string? expression = null)
	{
		using CancellationTokenSource timeout = new(TimeSpan.FromSeconds(5));
		try
		{
			while (!condition())
			{
				await Task.Delay(10, timeout.Token);
			}
		}
		catch (OperationCanceledException) when (timeout.IsCancellationRequested)
		{
			Assert.IsTrue(condition(), $"Timed out waiting for: {expression}");
		}
	}

	private sealed class Fixture : IAsyncDisposable
	{
		private readonly ServiceProvider _provider;
		private readonly List<(DataStoreSegmentId, DataStorePartitionKey, byte[])> _entries = new();
		public DataStoreSettings Settings { get; } = new()
		{
			Enabled = true, BlockPartitions = new() { Enabled = true },
			PartitionMergeMinEntries = int.MaxValue, PartitionMergeMaxEntries = int.MaxValue, PartitionMergeDeltaBytesBudget = 0,
		};
		public IOptionsMonitor<DataStoreSettings> Options { get; }
		public BlockMaintenanceService Coordinator { get; }
		public DataStoreTablePartition<DataStoreBlobRecord> Partition { get; }
		public BlockPartitionStore Store => (BlockPartitionStore)typeof(DataStoreTablePartition<DataStoreBlobRecord>).GetField("_store", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(Partition)!;
		public Func<Task>? BeforeAppend { get; set; }
		public Func<Task>? BeforeReplay { get; set; }
		public bool SkipSegment { get; set; }
		public Func<Task>? OnWritten { get; set; }
		public int AppendAttempts { get; private set; }

		public Fixture(int maxRecords = 100, int pendingEntries = 100, TimeSpan? turnDuration = null, bool coordinated = true, bool maintenanceEnabled = true)
		{
			Settings.BlockPartitions.Enabled = maintenanceEnabled;
			Options = Mock.Of<IOptionsMonitor<DataStoreSettings>>(m => m.CurrentValue == Settings);
			Coordinator = new(Options, NullLogger<BlockMaintenanceService>.Instance) { RetryInterval = TimeSpan.FromMilliseconds(10), ReaderHandoffWaitLimit = turnDuration ?? TimeSpan.FromMilliseconds(100) };
			Mock<IDataStoreTableLog> log = new();
			log.Setup(x => x.GetEntriesAsync(It.IsAny<DataStoreSegmentId?>(), It.IsAny<Action<DataStoreSegmentId, Exception>?>(), It.IsAny<CancellationToken>()))
				.Returns((DataStoreSegmentId? _, Action<DataStoreSegmentId, Exception>? skipped, CancellationToken token) => ReplayAsync(skipped, token));
			log.Setup(x => x.InsertAsync(It.IsAny<DataStorePartitionKey>(), It.IsAny<byte[]>(), It.IsAny<CancellationToken>()))
				.Returns(async (DataStorePartitionKey key, byte[] payload, CancellationToken token) =>
				{
					AppendAttempts++;
					if (BeforeAppend != null)
					{
						await BeforeAppend();
					}
					token.ThrowIfCancellationRequested();
					_entries.Add((DataStoreSegmentId.NewId(), key, payload));
				});
			log.Setup(x => x.FlushAsync()).Returns(Task.CompletedTask);
			log.Setup(x => x.RunGarbageCollectionAsync(It.IsAny<CancellationToken>())).ReturnsAsync(1);
			log.Setup(x => x.DropPartitionAsync(It.IsAny<CancellationToken>())).Returns(() =>
			{
				_entries.Clear();
				return Task.CompletedTask;
			});
			ServiceCollection services = new();
			services.AddLogging();
			services.AddSingleton(Options);
			if (coordinated)
			{
				services.AddSingleton(Coordinator);
			}
			services.AddSingleton(Coordinator.Budget);
			services.AddSingleton(TracerProvider.Default.GetTracer("block-admission-tests"));
			services.AddSingleton(Mock.Of<IDataStoreTableLogService>(m => m.GetLogFor(It.IsAny<KeyspaceId>(), It.IsAny<TableType>(), It.IsAny<string>()) == log.Object));
			_provider = services.BuildServiceProvider();
			PartitionStoreSelection selection = new(PartitionStoreEngine.Block, new()
			{
				MaxPartitionRecords = maxRecords, MaxPendingEntries = pendingEntries, MaxPendingBytes = 1024 * 1024,
				TargetBlockBytes = 1024, MaxPublishRecords = 1, HandoffToReaders = true,
			});
			Partition = new(_provider, new("admission"), TableType.Blob, "00", selection, (_, _, _, _) => OnWritten?.Invoke() ?? Task.CompletedTask);
		}

		public void AddRemote(DataStoreSegmentId segment, DataStorePartitionKey key, byte[] bytes) => _entries.Add((segment, key, bytes));

		private async IAsyncEnumerable<(DataStoreSegmentId, DataStorePartitionKey, byte[])> ReplayAsync(Action<DataStoreSegmentId, Exception>? skipped, [EnumeratorCancellation] CancellationToken token)
		{
			(DataStoreSegmentId, DataStorePartitionKey, byte[])[] entries = _entries.ToArray();
			if (SkipSegment)
			{
				skipped?.Invoke(DataStoreSegmentId.NewId(), new InvalidOperationException("unreadable segment"));
			}
			if (BeforeReplay != null)
			{
				await BeforeReplay();
			}
			foreach ((DataStoreSegmentId segment, DataStorePartitionKey key, byte[] bytes) in entries)
			{
				token.ThrowIfCancellationRequested();
				yield return (segment, key, bytes);
			}
		}

		public async ValueTask DisposeAsync()
		{
			await Coordinator.StopAsync(default);
			Partition.Dispose();
			Coordinator.Dispose();
			await _provider.DisposeAsync();
		}
	}
}
