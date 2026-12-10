// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class BlockMaintenanceBudgetTests
{
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task UncontendedAndInvalidRequestsAsync(bool fifo)
	{
		BlockMaintenanceBudget budget = new(100, 2, fifo);
		ValueTask<BlockMaintenanceBudget.Lease> immediate = budget.ReserveAsync(10, default);
		Assert.IsTrue(immediate.IsCompletedSuccessfully);
		using (BlockMaintenanceBudget.Lease lease = await immediate)
		{
			Assert.AreEqual((10L, 0L, 1), budget.Usage);
		}
		await Assert.ThrowsExactlyAsync<ArgumentOutOfRangeException>(async () => await budget.ReserveAsync(-1, default));
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(async () => await budget.ReserveAsync(101, default));
		using CancellationTokenSource canceled = new();
		await canceled.CancelAsync();
		await Assert.ThrowsExactlyAsync<OperationCanceledException>(async () => await budget.ReserveAsync(10, canceled.Token));
		AssertDrained(budget);
	}

	[TestMethod]
	public async Task OnlyQueueHeadReceivesReleasedSlotAsync()
	{
		BlockMaintenanceBudget budget = new(100, 1, useFifoAdmission: true);
		using BlockMaintenanceBudget.Lease held = budget.TryReserve(1)!;
		Task<BlockMaintenanceBudget.Lease>[] waiting = Enumerable.Range(0, 64)
			.Select(_ => budget.ReserveAsync(1, default).AsTask()).ToArray();
		Assert.AreEqual(waiting.Length, budget.WaitingOperations);
		held.Dispose();
		for (int i = 0; i < waiting.Length; i++)
		{
			using BlockMaintenanceBudget.Lease granted = await waiting[i].WaitAsync(s_timeout);
			Assert.AreEqual((1L, 0L, 1), budget.Usage);
			Assert.AreEqual(waiting.Length - i - 1, budget.WaitingOperations);
			Assert.IsTrue(waiting.Skip(i + 1).All(task => !task.IsCompleted));
			Assert.IsNull(budget.TryReserve(0));
		}
		AssertDrained(budget);
		using BlockMaintenanceBudget.Lease? maintenance = budget.TryReserve(100);
		Assert.IsNotNull(maintenance, "Opportunistic work resumes when construction drains.");
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task DisabledModePreservesNonblockingBargingAsync(bool fifo)
	{
		BlockMaintenanceBudget budget = new(100, 3, fifo);
		using BlockMaintenanceBudget.Lease held = budget.TryReserve(60)!;
		using CancellationTokenSource cancellation = new();
		Task<BlockMaintenanceBudget.Lease> head = budget.ReserveAsync(70, cancellation.Token).AsTask();
		using BlockMaintenanceBudget.Lease? newcomer = budget.TryReserve(1);
		Assert.AreEqual(fifo, newcomer == null);
		await cancellation.CancelAsync();
		await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => head);
		Assert.AreEqual(0, budget.WaitingOperations);
	}

	[TestMethod]
	public async Task NewArrivalsCannotBypassLargeHeadAsync()
	{
		BlockMaintenanceBudget budget = new(100, 3, useFifoAdmission: true);
		using BlockMaintenanceBudget.Lease held = budget.TryReserve(60)!;
		Task<BlockMaintenanceBudget.Lease> head = budget.ReserveAsync(70, default).AsTask();
		Assert.IsNull(budget.TryReserve(1), "A free slot and bytes do not permit barging.");
		Task<BlockMaintenanceBudget.Lease> tail = budget.ReserveAsync(40, default).AsTask();
		Assert.AreEqual(2, budget.WaitingOperations);
		held.Dispose();
		using (BlockMaintenanceBudget.Lease first = await head.WaitAsync(s_timeout))
		{
			Assert.AreEqual((70L, 0L, 1), budget.Usage);
			Assert.IsFalse(tail.IsCompleted);
		}
		using (BlockMaintenanceBudget.Lease last = await tail.WaitAsync(s_timeout))
		{
			Assert.AreEqual((40L, 0L, 1), budget.Usage);
		}
		AssertDrained(budget);
	}

	[TestMethod]
	public async Task RetiredReleaseGrantsOnlyFittingConsecutiveHeadsAsync()
	{
		BlockMaintenanceBudget budget = new(100, 3, useFifoAdmission: true);
		budget.AddRetired(100);
		Task<BlockMaintenanceBudget.Lease> first = budget.ReserveAsync(20, default).AsTask();
		Task<BlockMaintenanceBudget.Lease> second = budget.ReserveAsync(30, default).AsTask();
		Task<BlockMaintenanceBudget.Lease> third = budget.ReserveAsync(60, default).AsTask();
		budget.AddRetired(-100);
		using (BlockMaintenanceBudget.Lease one = await first.WaitAsync(s_timeout))
		using (BlockMaintenanceBudget.Lease two = await second.WaitAsync(s_timeout))
		{
			Assert.AreEqual((50L, 0L, 2), budget.Usage);
			Assert.AreEqual(1, budget.WaitingOperations);
			Assert.IsFalse(third.IsCompleted);
		}
		using (BlockMaintenanceBudget.Lease three = await third.WaitAsync(s_timeout))
		{
			Assert.AreEqual((60L, 0L, 1), budget.Usage);
		}
		AssertDrained(budget);
	}

	[TestMethod]
	[DataRow(0)]
	[DataRow(1)]
	[DataRow(2)]
	public async Task CancellationUnlinksHeadMiddleOrTailAsync(int canceledIndex)
	{
		BlockMaintenanceBudget budget = new(100, 3, useFifoAdmission: true);
		using BlockMaintenanceBudget.Lease held = budget.TryReserve(60)!;
		using CancellationTokenSource cancellation = new();
		Task<BlockMaintenanceBudget.Lease>[] waiting = Enumerable.Range(0, 3)
			.Select(i => budget.ReserveAsync(i == 0 ? 100 : 10, i == canceledIndex ? cancellation.Token : default).AsTask()).ToArray();
		await cancellation.CancelAsync();
		await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => waiting[canceledIndex]);
		if (canceledIndex == 0)
		{
			Assert.AreEqual((80L, 0L, 3), budget.Usage, "Removing the blocked head must grant successors without another arrival.");
			Assert.AreEqual(0, budget.WaitingOperations);
		}
		else
		{
			Assert.AreEqual(2, budget.WaitingOperations);
		}
		held.Dispose();
		for (int i = 0; i < waiting.Length; i++)
		{
			if (i != canceledIndex)
			{
				using BlockMaintenanceBudget.Lease lease = await waiting[i].WaitAsync(s_timeout);
			}
		}
		AssertDrained(budget);
	}

	[TestMethod]
	[DataRow("lease", false)]
	[DataRow("lease", true)]
	[DataRow("retired", false)]
	[DataRow("retired", true)]
	[DataRow("cancel", false)]
	[DataRow("cancel", true)]
	public async Task AlreadyCanceledHeadsAreSkippedBeforeGrantAsync(string progress, bool oversized)
	{
		BlockMaintenanceBudget budget = new(100, 2, useFifoAdmission: true);
		using CancellationTokenSource cancellation = new(), blockerCancellation = new();
		using BlockMaintenanceBudget.Lease? held = progress == "retired" ? null : budget.TryReserve(progress == "cancel" ? 60 : 100);
		if (progress == "retired")
		{
			budget.AddRetired(100);
		}
		Task<BlockMaintenanceBudget.Lease>? blocker = progress == "cancel" ? budget.ReserveAsync(80, blockerCancellation.Token).AsTask() : null;
		Task<BlockMaintenanceBudget.Lease>[] canceledRequests = Enumerable.Range(0, 3)
			.Select(_ => budget.ReserveAsync(oversized ? 200 : 70, cancellation.Token, allowOversizedRecord: true).AsTask()).ToArray();
		Task<BlockMaintenanceBudget.Lease> successor = budget.ReserveAsync(10, default).AsTask();
		TaskCompletionSource callbackEntered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using ManualResetEventSlim finishCallback = new();
		// Callbacks run in reverse registration order. Delay unlinking while cancellation is visible.
		await using CancellationTokenRegistration registration = cancellation.Token.Register(() =>
		{
			callbackEntered.TrySetResult();
			Assert.IsTrue(finishCallback.Wait(s_timeout));
		});
		Task cancel = cancellation.CancelAsync();
		(long ScratchBytes, long RetiredBytes, int Operations) usageAfterProgress;
		int waitingAfterProgress;
		try
		{
			await callbackEntered.Task.WaitAsync(s_timeout);
			Assert.IsTrue(cancellation.IsCancellationRequested);
			switch (progress)
			{
				case "lease":
					held!.Dispose();
					break;
				case "retired":
					budget.AddRetired(-100);
					break;
				case "cancel":
					await blockerCancellation.CancelAsync();
					break;
			}
			usageAfterProgress = budget.Usage;
			waitingAfterProgress = budget.WaitingOperations;
		}
		finally
		{
			finishCallback.Set();
			held?.Dispose();
		}
		await cancel.WaitAsync(s_timeout);
		int canceled = 0;
		foreach (Task<BlockMaintenanceBudget.Lease> request in canceledRequests)
		{
			try
			{
				// Dispose even an unexpected grant so a regression cannot strand its successor.
				using BlockMaintenanceBudget.Lease unexpected = await request.WaitAsync(s_timeout);
			}
			catch (OperationCanceledException)
			{
				canceled++;
			}
		}
		using (BlockMaintenanceBudget.Lease next = await successor.WaitAsync(s_timeout))
		{
			Assert.AreEqual((10L, 0L, 1), budget.Usage);
		}
		if (blocker != null)
		{
			await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => blocker);
		}
		Assert.AreEqual(canceledRequests.Length, canceled);
		Assert.AreEqual(progress == "cancel" ? (70L, 0L, 2) : (10L, 0L, 1), usageAfterProgress);
		Assert.AreEqual(0, waitingAfterProgress, "Canceled heads must not block fitting work while their callbacks are delayed.");
		AssertDrained(budget);
	}

	[TestMethod]
	public async Task GrantWinsOverLaterCancellationAsync()
	{
		BlockMaintenanceBudget budget = new(100, 1, useFifoAdmission: true);
		using CancellationTokenSource cancellation = new();
		using BlockMaintenanceBudget.Lease held = budget.TryReserve(100)!;
		Task<BlockMaintenanceBudget.Lease> waiting = budget.ReserveAsync(25, cancellation.Token).AsTask();
		held.Dispose();
		await cancellation.CancelAsync();
		using (BlockMaintenanceBudget.Lease granted = await waiting.WaitAsync(s_timeout))
		{
			Assert.AreEqual((25L, 0L, 1), budget.Usage);
			granted.Dispose();
			granted.Dispose();
		}
		AssertDrained(budget);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task OversizedReservationWaitsForRetiredCoverageAsync(bool fifo)
	{
		BlockMaintenanceBudget budget = new(100, 3, fifo);
		using BlockMaintenanceBudget.Lease held = budget.TryReserve(80)!;
		budget.AddRetired(60, held);
		Assert.AreEqual((20L, 60L, 1), budget.Usage);
		Task<BlockMaintenanceBudget.Lease> waiting = budget.ReserveAsync(200, default, allowOversizedRecord: true).AsTask();
		held.Dispose();
		Assert.AreEqual((0L, 60L, 0), budget.Usage);
		Assert.IsFalse(waiting.IsCompleted);
		budget.AddRetired(-60);
		using (BlockMaintenanceBudget.Lease oversized = await waiting.WaitAsync(s_timeout))
		{
			Assert.AreEqual((200L, 0L, 1), budget.Usage);
			Assert.IsNull(budget.TryReserve(0));
		}
		AssertDrained(budget);
	}

	[TestMethod]
	public async Task CancelingOversizedHeadUnblocksSmallWorkAsync()
	{
		BlockMaintenanceBudget budget = new(100, 3, useFifoAdmission: true);
		budget.AddRetired(10);
		using CancellationTokenSource cancellation = new();
		Task<BlockMaintenanceBudget.Lease> oversized = budget.ReserveAsync(200, cancellation.Token, allowOversizedRecord: true).AsTask();
		Task<BlockMaintenanceBudget.Lease> small = budget.ReserveAsync(20, default).AsTask();
		await cancellation.CancelAsync();
		await Assert.ThrowsExactlyAsync<TaskCanceledException>(() => oversized);
		using (BlockMaintenanceBudget.Lease lease = await small.WaitAsync(s_timeout))
		{
			Assert.AreEqual((20L, 10L, 1), budget.Usage);
		}
		budget.AddRetired(-10);
		AssertDrained(budget);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ConcurrentEnqueueCancellationAndReleaseDrainAsync(bool fifo)
	{
		for (int round = 0; round < 100; round++)
		{
			BlockMaintenanceBudget budget = new(100, 4, fifo);
			using BlockMaintenanceBudget.Lease held = budget.TryReserve(100)!;
			using CancellationTokenSource cancellation = new();
			Task[] work = Enumerable.Range(0, 32).Select(i => Task.Run(async () =>
			{
				try
				{
					using BlockMaintenanceBudget.Lease lease = await budget.ReserveAsync(i % 5 == 0 ? 200 : 10 + i,
						i % 2 == 0 ? cancellation.Token : default, allowOversizedRecord: true);
					Assert.IsTrue(budget.Usage.Operations is > 0 and <= 4);
					await Task.Yield();
				}
				catch (OperationCanceledException) when (i % 2 == 0 && cancellation.IsCancellationRequested)
				{
				}
			})).ToArray();
			Task cancel = Task.Run(async () => await cancellation.CancelAsync());
			held.Dispose();
			await Task.WhenAll(work.Append(cancel)).WaitAsync(s_timeout);
			AssertDrained(budget);
		}
	}

	private static void AssertDrained(BlockMaintenanceBudget budget)
	{
		Assert.AreEqual((0L, 0L, 0), budget.Usage);
		Assert.AreEqual(0, budget.WaitingOperations);
	}
}
