// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Implementation;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreReplicationCapacityTests
{
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	private static DataStoreReplicationCapacity Create(Meter meter, int budget, int count, int ceiling, bool reserveShares = false)
		=> new(budget, meter, "test", Enumerable.Range(0, count).Select(index =>
		{
			int share = budget / count + (index < budget % count ? 1 : 0);
			return (share, Math.Max(share, Math.Min(ceiling, budget)), index.ToString(System.Globalization.CultureInfo.InvariantCulture), "Ref");
		}), reserveShares);

	private static async Task<IDisposable> AcquireAsync(DataStoreReplicationCapacity.Job job)
	{
		using CancellationTokenSource timeout = new(s_timeout);
		return await job.AcquireAsync(timeout.Token);
	}

	[TestMethod]
	[DataRow(4, 4)]
	[DataRow(256, 50)]
	public async Task InventoryBorrowingIsGloballyBoundedAndPreservesReturningSharesAsync(int budget, int count)
	{
		using Meter meter = new(nameof(InventoryBorrowingIsGloballyBoundedAndPreservesReturningSharesAsync));
		using DataStoreReplicationCapacity capacity = Create(meter, budget, count, budget, reserveShares: true);
		List<IDisposable> held = new();
		int[] active = new int[count];
		try
		{
			for (int index = 0; index < count - 1; index++)
			{
				for (int lane = 0; lane < capacity.Jobs[index].Share; lane++)
				{
					held.Add(await AcquireAsync(capacity.Jobs[index]));
					active[index]++;
				}
			}
			int borrowed = 0;
			for (int index = 0; borrowed < budget; index++)
			{
				while (active[index] < capacity.Jobs[index].Limit && borrowed < budget)
				{
					held.Add(await AcquireAsync(capacity.Jobs[index]));
					active[index]++;
					borrowed++;
				}
			}
			int waitingIndex = Enumerable.Range(0, count - 1).First(index => active[index] < capacity.Jobs[index].Limit);
			using CancellationTokenSource cancellation = new(s_timeout);
			Task<IDisposable> canceled = capacity.Jobs[waitingIndex].AcquireAsync(cancellation.Token).AsTask();
			Assert.IsFalse(canceled.IsCompleted);
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => canceled);
			Task<IDisposable> waiting = AcquireAsync(capacity.Jobs[waitingIndex]);
			for (int lane = 0; lane < capacity.Jobs[^1].Share; lane++)
			{
				held.Add(await AcquireAsync(capacity.Jobs[^1]));
			}
			Assert.AreEqual(2 * budget, held.Count);
			Assert.IsFalse(waiting.IsCompleted, "Reserved shares cannot be borrowed by other inventories.");
			held[0].Dispose();
			using IDisposable resumed = await waiting;
		}
		finally
		{
			foreach (IDisposable lease in held)
			{
				lease.Dispose();
			}
		}
	}

	[TestMethod]
	public async Task ReturningJobReceivesReleasedBorrowedCapacityBeforeTheBorrowerAsync()
	{
		using Meter meter = new(nameof(ReturningJobReceivesReleasedBorrowedCapacityBeforeTheBorrowerAsync));
		using DataStoreReplicationCapacity capacity = Create(meter, 3, 3, 3);
		using IDisposable slow = await AcquireAsync(capacity.Jobs[0]);
		using IDisposable other = await AcquireAsync(capacity.Jobs[0]);
		using IDisposable boundary = await AcquireAsync(capacity.Jobs[2]);
		// The cursor favors the borrower; both requests must be queued before any release.
		Task<IDisposable> borrower = AcquireAsync(capacity.Jobs[0]);
		Task<IDisposable> returning = AcquireAsync(capacity.Jobs[1]);
		Assert.IsFalse(borrower.IsCompleted);
		Assert.IsFalse(returning.IsCompleted);
		boundary.Dispose();
		using IDisposable small = await returning;
		Assert.IsFalse(borrower.IsCompleted, "Below-share demand precedes borrowing even when the cursor favors the borrower.");
		small.Dispose();
		using IDisposable resumed = await borrower;
	}

	[TestMethod]
	public async Task EveryReturningJobGetsATurnBeforeBorrowingResumesAsync()
	{
		using Meter meter = new(nameof(EveryReturningJobGetsATurnBeforeBorrowingResumesAsync));
		using DataStoreReplicationCapacity capacity = Create(meter, 4, 4, 4);
		List<IDisposable> held = new();
		try
		{
			for (int index = 0; index < 4; index++)
			{
				held.Add(await AcquireAsync(capacity.Jobs[0]));
			}
			Task<IDisposable>[] returning = capacity.Jobs.Skip(1).Select(job => AcquireAsync(job)).ToArray();
			for (int index = 0; index < returning.Length; index++)
			{
				held[index].Dispose();
				held.Add(await returning[index].WaitAsync(s_timeout));
				Assert.AreEqual(index + 1, returning.Count(task => task.IsCompletedSuccessfully));
			}
		}
		finally
		{
			foreach (IDisposable lease in held)
			{
				lease.Dispose();
			}
		}
	}

	[TestMethod]
	public async Task CanceledHeadAndRepeatedRetriesDoNotBlockTheNextLaneAsync()
	{
		using Meter meter = new(nameof(CanceledHeadAndRepeatedRetriesDoNotBlockTheNextLaneAsync));
		using DataStoreReplicationCapacity capacity = Create(meter, 2, 2, 2);
		using IDisposable slow = await AcquireAsync(capacity.Jobs[0]);
		async Task CancelHeadAsync()
		{
			using CancellationTokenSource cancellation = new(s_timeout);
			using IDisposable boundary = await AcquireAsync(capacity.Jobs[0]);
			Task<IDisposable> canceled = capacity.Jobs[1].AcquireAsync(cancellation.Token).AsTask();
			Task<IDisposable> next = AcquireAsync(capacity.Jobs[1]);
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => canceled);
			boundary.Dispose();
			using IDisposable admitted = await next.WaitAsync(s_timeout);
		}
		for (int iteration = 0; iteration < 30; iteration++)
		{
			await CancelHeadAsync();
		}
	}

	[TestMethod]
	public async Task CancellationRacingAGrantAlwaysReturnsCapacityAsync()
	{
		using Meter meter = new(nameof(CancellationRacingAGrantAlwaysReturnsCapacityAsync));
		using DataStoreReplicationCapacity capacity = Create(meter, 2, 2, 2);
		using IDisposable slow = await AcquireAsync(capacity.Jobs[0]);
		async Task RaceCancellationAsync()
		{
			using CancellationTokenSource cancellation = new(s_timeout);
			using IDisposable boundary = await AcquireAsync(capacity.Jobs[0]);
			Task<IDisposable> acquire = capacity.Jobs[1].AcquireAsync(cancellation.Token).AsTask();
			await Task.WhenAll(Task.Run(boundary.Dispose), cancellation.CancelAsync());
			try
			{
				using IDisposable lease = await acquire.WaitAsync(s_timeout);
			}
			catch (OperationCanceledException)
			{
			}
			using IDisposable recovered = await AcquireAsync(capacity.Jobs[0]);
		}
		for (int iteration = 0; iteration < 100; iteration++)
		{
			await RaceCancellationAsync();
		}
	}

	[TestMethod]
	public async Task DisposingCoordinatorRejectsWaitersAndAllowsOutstandingLeasesToDrainAsync()
	{
		using Meter meter = new(nameof(DisposingCoordinatorRejectsWaitersAndAllowsOutstandingLeasesToDrainAsync));
		using DataStoreReplicationCapacity capacity = Create(meter, 2, 2, 2);
		using IDisposable first = await AcquireAsync(capacity.Jobs[0]);
		using IDisposable second = await AcquireAsync(capacity.Jobs[0]);
		Task<IDisposable> waiting = AcquireAsync(capacity.Jobs[1]);
		capacity.Dispose();
		await Assert.ThrowsExactlyAsync<ObjectDisposedException>(() => waiting);
		first.Dispose();
		first.Dispose();
		await Assert.ThrowsExactlyAsync<ObjectDisposedException>(() => AcquireAsync(capacity.Jobs[1]));
	}

	[TestMethod]
	public async Task TelemetryFailuresCannotLeakGrantedCapacityAsync()
	{
		using Meter meter = new(nameof(TelemetryFailuresCannotLeakGrantedCapacityAsync));
		using MeterListener listener = new();
		listener.InstrumentPublished = (instrument, observer) =>
		{
			if (instrument.Meter.Name == meter.Name && instrument.Name.EndsWith("wait.duration", StringComparison.Ordinal))
			{
				observer.EnableMeasurementEvents(instrument);
			}
		};
		int measurements = 0;
		listener.SetMeasurementEventCallback<double>((_, _, _, _) =>
		{
			Interlocked.Increment(ref measurements);
			throw new InvalidOperationException("Simulated listener failure.");
		});
		listener.Start();
		using DataStoreReplicationCapacity capacity = Create(meter, 1, 1, 1);
		for (int index = 0; index < 3; index++)
		{
			using IDisposable lease = await AcquireAsync(capacity.Jobs[0]);
		}
		Assert.AreEqual(3, measurements);
	}

	[TestMethod]
	public async Task MetricsSeparateLeasedCapacityWaitingAndBorrowingAsync()
	{
		using Meter meter = new(nameof(MetricsSeparateLeasedCapacityWaitingAndBorrowingAsync));
		using MeterListener listener = new();
		Dictionary<(string Metric, string Namespace), int> observed = new();
		listener.InstrumentPublished = (instrument, observer) =>
		{
			if (instrument.Meter.Name == meter.Name)
			{
				observer.EnableMeasurementEvents(instrument);
			}
		};
		listener.SetMeasurementEventCallback<int>((instrument, value, tags, _) =>
		{
			foreach (KeyValuePair<string, object?> tag in tags)
			{
				if (tag.Key == "namespace")
				{
					observed[(instrument.Name, (string)tag.Value!)] = value;
				}
			}
		});
		listener.Start();
		using DataStoreReplicationCapacity capacity = Create(meter, 2, 2, 2);
		using IDisposable first = await AcquireAsync(capacity.Jobs[0]);
		using IDisposable second = await AcquireAsync(capacity.Jobs[0]);
		using CancellationTokenSource cancellation = new(s_timeout);
		Task<IDisposable> waiting = capacity.Jobs[1].AcquireAsync(cancellation.Token).AsTask();
		listener.RecordObservableInstruments();
		Assert.AreEqual(2, observed[("datastore-replication.capacity.active", "0")]);
		Assert.AreEqual(1, observed[("datastore-replication.capacity.borrowed", "0")]);
		Assert.AreEqual(1, observed[("datastore-replication.capacity.waiting", "1")]);
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => waiting);
		first.Dispose();
		second.Dispose();
		listener.RecordObservableInstruments();
		Assert.IsTrue(observed.Values.All(value => value == 0));
		capacity.Dispose();
		observed.Clear();
		listener.RecordObservableInstruments();
		Assert.HasCount(0, observed);
	}

	[TestMethod]
	public async Task IndependentConfigurationsDoNotShareCapacityAsync()
	{
		using Meter meter = new(nameof(IndependentConfigurationsDoNotShareCapacityAsync));
		using DataStoreReplicationCapacity first = Create(meter, 1, 1, 1);
		using DataStoreReplicationCapacity second = Create(meter, 1, 1, 1);
		using IDisposable firstLease = await AcquireAsync(first.Jobs[0]);
		using IDisposable secondLease = await AcquireAsync(second.Jobs[0]);
	}
}
