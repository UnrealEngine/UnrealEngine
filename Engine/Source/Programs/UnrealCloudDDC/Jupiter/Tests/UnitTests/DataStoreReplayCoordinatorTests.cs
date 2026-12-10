// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.DataStore;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreReplayCoordinatorTests
{
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);
	private static DataStoreSegmentId Segment(uint serial) => new(0, 1, serial, 0);
	private static TaskCompletionSource Signal() => new(TaskCreationOptions.RunContinuationsAsynchronously);

	[TestMethod]
	public async Task ArrivalsCoalesceIntoOneOrderedPassWithEarliestSegmentAndPackingAsync()
	{
		DataStoreReplayCoordinator coordinator = new();
		TaskCompletionSource release = Signal();
		List<(DataStoreSegmentId Segment, long Requests, bool Pack)> passes = new();
		int active = 0;
		async Task<bool> Run(DataStoreReplayBatch batch, CancellationToken token)
		{
			Assert.AreEqual(1, Interlocked.Increment(ref active));
			try
			{
				passes.Add((batch.Segment, batch.Requests, batch.PackOnAdmission));
				if (passes.Count == 1)
				{
					await release.Task.WaitAsync(token);
				}
				return true;
			}
			finally
			{
				Interlocked.Decrement(ref active);
			}
		}
		Task<bool> first = coordinator.RunAsync(Segment(3), false, Run, default);
		Task<bool> second = coordinator.RunAsync(Segment(2), false, Run, default);
		Task<bool> third = coordinator.RunAsync(Segment(1), true, Run, default);
		Task<bool> fourth = coordinator.RunAsync(Segment(4), false, Run, default);
		Assert.AreEqual(1, passes.Count);
		Assert.IsFalse(second.IsCompleted);
		release.SetResult();
		await Task.WhenAll(first, second, third, fourth).WaitAsync(s_timeout);
		CollectionAssert.AreEqual(new[] { (Segment(3), 1L, false), (Segment(1), 3L, true) }, passes);
	}

	[TestMethod]
	public async Task SameSegmentArrivalAfterCaptureStillRunsAgainAsync()
	{
		DataStoreReplayCoordinator coordinator = new();
		TaskCompletionSource release = Signal();
		int passes = 0;
		async Task<bool> Run(DataStoreReplayBatch batch, CancellationToken token)
		{
			if (++passes == 1)
			{
				await release.Task.WaitAsync(token);
			}
			return true;
		}
		Task<bool> first = coordinator.RunAsync(Segment(1), false, Run, default);
		Task<bool> second = coordinator.RunAsync(Segment(1), false, Run, default);
		release.SetResult();
		await Task.WhenAll(first, second).WaitAsync(s_timeout);
		Assert.AreEqual(2, passes);
	}

	[TestMethod]
	public async Task CancelingQueuedCallerPreservesItsSegmentForOtherCallersAsync()
	{
		DataStoreReplayCoordinator coordinator = new();
		TaskCompletionSource release = Signal();
		using CancellationTokenSource cancellation = new();
		List<DataStoreSegmentId> starts = new();
		async Task<bool> Run(DataStoreReplayBatch batch, CancellationToken token)
		{
			starts.Add(batch.Segment);
			if (starts.Count == 1)
			{
				await release.Task.WaitAsync(token);
			}
			return true;
		}
		Task<bool> first = coordinator.RunAsync(Segment(3), false, Run, default);
		Task<bool> canceled = coordinator.RunAsync(Segment(1), false, Run, cancellation.Token);
		Task<bool> survivor = coordinator.RunAsync(Segment(2), false, Run, default);
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => canceled.WaitAsync(s_timeout));
		release.SetResult();
		await Task.WhenAll(first, survivor).WaitAsync(s_timeout);
		CollectionAssert.AreEqual(new[] { Segment(3), Segment(1) }, starts);
	}

	[TestMethod]
	public async Task FailedOwnerRewindsTheNextBatchBeforeItCanAdvanceAsync()
	{
		DataStoreReplayCoordinator coordinator = new();
		TaskCompletionSource release = Signal();
		int passes = 0;
		async Task<bool> Run(DataStoreReplayBatch batch, CancellationToken token)
		{
			Assert.AreEqual(Segment(1), batch.Segment);
			if (++passes == 1)
			{
				await release.Task.WaitAsync(token);
				throw new InvalidOperationException("failed before enumeration");
			}
			return true;
		}
		Task<bool> first = coordinator.RunAsync(Segment(1), false, Run, default);
		Task<bool> second = coordinator.RunAsync(Segment(3), false, Run, default);
		release.SetResult();
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => first.WaitAsync(s_timeout));
		Assert.IsTrue(await second.WaitAsync(s_timeout));
		Assert.AreEqual(2, passes);
	}

	[TestMethod]
	public async Task CanceledOwnerLeavesARewindForALiveCallerAsync()
	{
		DataStoreReplayCoordinator coordinator = new();
		using CancellationTokenSource cancellation = new();
		TaskCompletionSource entered = Signal();
		int passes = 0;
		async Task<bool> Run(DataStoreReplayBatch batch, CancellationToken token)
		{
			Assert.AreEqual(Segment(1), batch.Segment);
			if (++passes == 1)
			{
				entered.SetResult();
				await Task.Delay(Timeout.InfiniteTimeSpan, token);
			}
			return true;
		}
		Task<bool> first = coordinator.RunAsync(Segment(1), false, Run, cancellation.Token);
		await entered.Task.WaitAsync(s_timeout);
		Task<bool> second = coordinator.RunAsync(Segment(2), false, Run, default);
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => first.WaitAsync(s_timeout));
		Assert.IsTrue(await second.WaitAsync(s_timeout));
	}

	[TestMethod]
	public async Task CanceledOnlyWaiterDoesNotLoseAnOlderPendingSegmentAsync()
	{
		DataStoreReplayCoordinator coordinator = new();
		TaskCompletionSource release = Signal();
		using CancellationTokenSource cancellation = new();
		Task<bool> first = coordinator.RunAsync(Segment(3), false, async (_, token) =>
		{
			await release.Task.WaitAsync(token);
			return true;
		}, default);
		Task<bool> pending = coordinator.RunAsync(Segment(1), false, (_, _) => throw new AssertFailedException("Canceled waiter must not run."), cancellation.Token);
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => pending.WaitAsync(s_timeout));
		release.SetResult();
		await first.WaitAsync(s_timeout);
		await coordinator.RunAsync(Segment(4), false, (batch, _) =>
		{
			Assert.AreEqual(Segment(1), batch.Segment);
			return Task.FromResult(true);
		}, default).WaitAsync(s_timeout);
	}

	[TestMethod]
	public async Task MaintenanceTryRunDoesNotJoinOrChangeQueuedRequestsAsync()
	{
		DataStoreReplayCoordinator coordinator = new();
		TaskCompletionSource release = Signal();
		Task<bool> first = coordinator.RunAsync(Segment(3), false, async (_, token) =>
		{
			await release.Task.WaitAsync(token);
			return true;
		}, default);
		Task<bool> pending = coordinator.RunAsync(Segment(2), false, (batch, _) =>
		{
			Assert.AreEqual(Segment(2), batch.Segment);
			Assert.AreEqual(1L, batch.Requests);
			Assert.IsFalse(batch.PackOnAdmission);
			return Task.FromResult(true);
		}, default);
		try
		{
			Assert.IsNull(await coordinator.TryRunAsync(Segment(1), true, (_, _) => throw new AssertFailedException("Busy maintenance must not run."), default).WaitAsync(s_timeout));
			Assert.IsFalse(first.IsCompleted);
			Assert.IsFalse(pending.IsCompleted);
		}
		finally
		{
			release.TrySetResult();
			await Task.WhenAll(first, pending).WaitAsync(s_timeout);
		}
		Assert.AreEqual(true, await coordinator.TryRunAsync(Segment(1), true, (batch, _) =>
		{
			Assert.AreEqual(Segment(1), batch.Segment);
			Assert.IsTrue(batch.PackOnAdmission);
			return Task.FromResult(true);
		}, default));
	}

	[TestMethod]
	public async Task MaintenanceTryRunClaimsPreservedPendingBatchBeforeNewArrivalsAsync()
	{
		DataStoreReplayCoordinator coordinator = new();
		TaskCompletionSource release = Signal(), releaseMaintenance = Signal();
		using CancellationTokenSource cancellation = new();
		Task<bool> first = coordinator.RunAsync(Segment(3), false, async (_, token) =>
		{
			await release.Task.WaitAsync(token);
			return true;
		}, default);
		Task<bool> pending = coordinator.RunAsync(Segment(1), false, (_, _) => throw new AssertFailedException("Canceled waiter must not run."), cancellation.Token);
		try
		{
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => pending.WaitAsync(s_timeout));
		}
		finally
		{
			release.TrySetResult();
			await first.WaitAsync(s_timeout);
		}
		Task<bool?> maintenance = coordinator.TryRunAsync(Segment(2), true, async (batch, token) =>
		{
			Assert.AreEqual(Segment(1), batch.Segment);
			Assert.AreEqual(2L, batch.Requests);
			Assert.IsTrue(batch.PackOnAdmission);
			await releaseMaintenance.Task.WaitAsync(token);
			return true;
		}, default);
		Task<bool> announcement = coordinator.RunAsync(Segment(4), false, (batch, _) =>
		{
			Assert.AreEqual(Segment(4), batch.Segment);
			return Task.FromResult(true);
		}, default);
		try
		{
			Assert.IsFalse(announcement.IsCompleted);
		}
		finally
		{
			releaseMaintenance.TrySetResult();
			await Task.WhenAll(maintenance, announcement).WaitAsync(s_timeout);
		}
		Assert.AreEqual(true, await maintenance);
	}

	[TestMethod]
	public async Task CloseRejectsPendingWorkAndWaitsForResourceOwnerAsync()
	{
		DataStoreReplayCoordinator coordinator = new();
		TaskCompletionSource release = Signal();
		bool disposed = false;
		Task<bool> first = coordinator.RunAsync(Segment(1), false, async (_, token) =>
		{
			await release.Task.WaitAsync(token);
			Assert.IsFalse(disposed);
			return true;
		}, default);
		Task<bool> pending = coordinator.RunAsync(Segment(2), false, (_, _) => throw new AssertFailedException("Closed queue must not run."), default);
		try
		{
			coordinator.Close(() => disposed = true);
			Assert.IsFalse(disposed);
			await Assert.ThrowsExactlyAsync<ObjectDisposedException>(() => coordinator.RunAsync(Segment(3), false, (_, _) => Task.FromResult(true), default));
			await Assert.ThrowsExactlyAsync<ObjectDisposedException>(() => pending.WaitAsync(s_timeout));
			Assert.IsFalse(first.IsCompleted);
			Assert.IsFalse(disposed);
		}
		finally
		{
			release.TrySetResult();
			await first.WaitAsync(s_timeout);
		}
		Assert.IsTrue(disposed);
	}
}
