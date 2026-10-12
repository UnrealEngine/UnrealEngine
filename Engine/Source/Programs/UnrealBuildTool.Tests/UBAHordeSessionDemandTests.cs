// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net.Http;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Compute.Clients;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

[TestClass]
public class UBAHordeSessionDemandTests
{
	// A compute client and the server behind it. Declared is every report the server wrote, in the order it wrote them; Stored is what it
	// holds. A stalled report is written by the server when its gate opens, even if the client has given up on it by then.
	sealed class FakeComputeClient(string? sessionId = null) : IComputeClient, IResourceNeedsOrdering
	{
		public string? SessionId { get; } = sessionId;
		public List<(ClusterId ClusterId, string Pool, Dictionary<string, int> Needs)> Declared { get; } = [];
		public Dictionary<string, int>? Stored { get; private set; }

		// This server, which ignores a report numbered before the one it holds; when false, an older server that keeps whichever it writes last
		public bool ServerOrdersResourceNeeds { get; set; }
		long _sequence;
		long _storedSequence;

		// When set, the next lease request blocks until released, standing in for allocation waiting on Horde
		public TaskCompletionSource? LeaseGate { get; set; }

		// When set, the next report blocks until released, standing in for a slow HTTP call
		public TaskCompletionSource? Gate { get; set; }
		public TaskCompletionSource InFlight { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);

		// Stands in for a Horde server too old to accept demand reports, or one that is down
		public bool Reject { get; set; }

		// The server stores the next report, but its response never arrives
		public bool LoseNextResponse { get; set; }

		// When set, a stalled report ignores cancellation, as an HTTP stack that does not abort a request in progress would
		public bool StallIgnoresCancellation { get; set; }

		// Most reports in flight at once: a server without sequence numbers keeps whichever lands last, so this must never pass 1
		public int MaxConcurrent { get; private set; }
		int _concurrent;

		public Task<ClusterId> GetClusterAsync(Requirements? requirements, string? requestId, ConnectionMetadataRequest? connection, ILogger logger, CancellationToken cancellationToken = default)
			=> Task.FromResult(new ClusterId("default"));

		public async Task<IComputeLease?> TryAssignWorkerAsync(ClusterId? clusterId, Requirements? requirements, string? requestId, ConnectionMetadataRequest? connection, bool? useUbaCache, ILogger logger, CancellationToken cancellationToken = default)
		{
			if (LeaseGate != null)
			{
				await LeaseGate.Task.WaitAsync(cancellationToken);
			}
			return null;
		}

		public async Task DeclareResourceNeedsAsync(ClusterId clusterId, string pool, Dictionary<string, int> resourceNeeds, CancellationToken cancellationToken = default)
		{
			lock (Declared)
			{
				MaxConcurrent = Math.Max(MaxConcurrent, ++_concurrent);
			}
			try
			{
				await DeclareAsync(clusterId, pool, resourceNeeds, cancellationToken);
			}
			finally
			{
				lock (Declared)
				{
					_concurrent--;
				}
			}
		}

		async Task DeclareAsync(ClusterId clusterId, string pool, Dictionary<string, int> resourceNeeds, CancellationToken cancellationToken)
		{
			if (Reject)
			{
				throw new ComputeClientException("404 Not Found: api/v2/compute/default/resource-needs");
			}
			long sequence = Interlocked.Increment(ref _sequence);
			TaskCompletionSource? gate = Gate;
			Gate = null;
			if (gate != null)
			{
				InFlight.TrySetResult();
				// The server finishes the write on its own; cancelling only stops the client waiting for it. A faulted gate is a request that failed unwritten.
				Task write = gate.Task.ContinueWith(t =>
				{
					t.GetAwaiter().GetResult();
					Write(clusterId, pool, resourceNeeds, sequence);
				}, TaskScheduler.Default);
				await (StallIgnoresCancellation ? write : write.WaitAsync(cancellationToken));
			}
			else
			{
				Write(clusterId, pool, resourceNeeds, sequence);
			}
			if (LoseNextResponse)
			{
				LoseNextResponse = false;
				throw new HttpRequestException("Connection reset");
			}
		}

		void Write(ClusterId clusterId, string pool, Dictionary<string, int> resourceNeeds, long sequence)
		{
			lock (Declared)
			{
				Declared.Add((clusterId, pool, resourceNeeds));
				if (!ServerOrdersResourceNeeds || sequence > _storedSequence)
				{
					Stored = resourceNeeds;
					_storedSequence = sequence;
				}
			}
			Written.Release();
		}

		public SemaphoreSlim Written { get; } = new(0);

		public int WriteCount
		{
			get
			{
				lock (Declared)
				{
					return Declared.Count;
				}
			}
		}

		public Task<UbaConfig> AllocateUbaCacheServerAsync(ClusterId clusterId, CancellationToken cancellationToken = default)
			=> throw new NotSupportedException();
	}

	sealed class ManualTime : TimeProvider
	{
		long _ticks;
		public override long TimestampFrequency => TimeSpan.TicksPerSecond;
		public override long GetTimestamp() => _ticks;
		public void Advance(TimeSpan time) => _ticks += time.Ticks;
	}

	sealed class LevelLogger : ILogger
	{
		public List<LogLevel> Levels { get; } = [];
		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;
		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			lock (Levels)
			{
				Levels.Add(logLevel);
			}
		}
	}

	static (UBAHordeSession, FakeComputeClient) CreateSession(string? pool, Func<string, IComputeClient>? createDemandClient = null, bool strict = false, ILogger? logger = null)
	{
		FakeComputeClient client = new();
		UnrealBuildAcceleratorHordeConfig hordeConfig = new() { HordeCluster = "default", OverrideHordePool = pool };
		UBAHordeSession session = new(new UnrealBuildAcceleratorConfig(), hordeConfig, client, "", strict, null, null, logger ?? NullLogger.Instance, createDemandClient);
		session.Time = new ManualTime(); // No test depends on how long it takes to run
		// The first coordinator tick resolves the cluster before demand is reported
		typeof(UBAHordeSession).GetField("_clusterId", BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(session, (ClusterId?)new ClusterId("default"));
		typeof(UBAHordeSession).GetField("_targetWorkerPlatform", BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(session, UBAExecutor.GetHostPlatform());
		return (session, client);
	}

	[TestMethod]
	public void NeededIsCappedAtMaxCores()
	{
		Assert.AreEqual(576, UBAHordeSession.GetCoresNeeded(400, 100, 500, 5, 576));
		Assert.AreEqual(30, UBAHordeSession.GetCoresNeeded(0, 0, 30, 5, 576));
	}

	[TestMethod]
	public void NeededIgnoresWorkBelowThreshold()
	{
		Assert.AreEqual(24, UBAHordeSession.GetCoresNeeded(16, 8, 4, 5, 576));
		Assert.AreEqual(28, UBAHordeSession.GetCoresNeeded(16, 8, 4, 0, 576));
	}

	[TestMethod]
	public void HelperIsActiveOnlyOnceItsSessionStarted()
	{
		// What UbaAgent logs before and after its session with the host starts (UbaAgent.cpp)
		Assert.IsFalse(UBAHordeSession.IsAgentSessionStartedLine("UbaAgent v5.6.0 (Cpu: 16, MaxCon: 8, Dir: \"/tmp/Uba\", StoreCapacity: 20Gb, Zone: none)"), "First output line");
		Assert.IsFalse(UBAHordeSession.IsAgentSessionStartedLine("Listening on 0.0.0.0:7001"));
		Assert.IsFalse(UBAHordeSession.IsAgentSessionStartedLine("Waiting to connect to 10.0.0.1:7000"));
		Assert.IsTrue(UBAHordeSession.IsAgentSessionStartedLine("----------- Session 3f2a started -----------"));
		Assert.IsTrue(UBAHordeSession.IsAgentSessionStartedLine("Client session 3f2a started"), "With -quiet");
		Assert.IsFalse(UBAHordeSession.IsAgentSessionStartedLine("Client session 3f2a done"));
	}

	[TestMethod]
	public void NeededStopsAtHeldCoresAtWorkerLimit()
	{
		Assert.AreEqual(24, UBAHordeSession.GetCoresNeeded(16, 8, 100, 5, 576, atWorkerLimit: true), "No more helpers will be leased for the backlog");
		Assert.AreEqual(124, UBAHordeSession.GetCoresNeeded(16, 8, 100, 5, 576, atWorkerLimit: false));
	}

	[TestMethod]
	public void SendsOnTenPercentChangeOrHeartbeat()
	{
		TimeSpan now = TimeSpan.Zero;
		// (coresNeeded, sentCoresNeeded, sentAnyDemand, sentDemandIsZero, demandMayBeHeld, lastDemandUncertain, sinceSent, demandIsZero)
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(100, 0, false, false, false, false, now, false), "first non-zero demand");
		Assert.IsFalse(UBAHordeSession.ShouldSendDemand(0, 0, false, false, false, false, now, true), "nothing to report");
		Assert.IsFalse(UBAHordeSession.ShouldSendDemand(109, 100, true, false, true, false, now, false), "under 10%");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(110, 100, true, false, true, false, now, false), "10% up");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(90, 100, true, false, true, false, now, false), "10% down");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(0, 100, true, false, true, false, now, true), "drop to zero");
		Assert.IsFalse(UBAHordeSession.ShouldSendDemand(100, 100, true, false, true, false, TimeSpan.FromSeconds(29), false), "before heartbeat");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(100, 100, true, false, true, false, TimeSpan.FromSeconds(30), false), "heartbeat");
		Assert.IsFalse(UBAHordeSession.ShouldSendDemand(0, 0, true, true, false, false, TimeSpan.FromMinutes(5), true), "no heartbeat once an all-zero report was accepted and nothing can overtake it");
		Assert.IsFalse(UBAHordeSession.ShouldSendDemand(0, 0, true, true, true, false, TimeSpan.FromSeconds(29), true), "no zero again once one was accepted, before the heartbeat");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(0, 0, true, true, true, false, TimeSpan.FromSeconds(30), true), "zero again on the heartbeat while Horde may still hold a late non-zero write");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(0, 0, true, false, true, false, now, true), "zero after a report with no cores needed but helpers held or work remaining");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(0, 0, true, false, true, false, TimeSpan.FromSeconds(30), false), "heartbeat while helpers are held or work remains");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(0, 0, true, true, false, false, now, false), "non-zero again after an all-zero report");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(0, 0, false, false, true, false, now, true), "zero after a first report whose outcome is unknown");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(0, 0, true, true, true, true, now, true), "zero again after an accepted zero, when a later non-zero report is unconfirmed");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(48, 0, false, false, true, false, now, false), "non-zero again until one is accepted");
		Assert.IsTrue(UBAHordeSession.ShouldSendDemand(48, 48, true, false, true, true, now, false), "the same demand again after a report whose outcome is unknown");
	}

	[TestMethod]
	public async Task ReportsAllKeysThenZeroOnFinishAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");

		await session.UpdateDemandAsync(48, 32, 8, 300);
		await session.UpdateDemandAsync(50, 32, 8, 290); // Under 10%, not sent
		await session.DisposeAsync();

		Assert.AreEqual(2, client.Declared.Count);
		Assert.AreEqual("ubapool", client.Declared[0].Pool);
		Assert.AreEqual(new ClusterId("default"), client.Declared[0].ClusterId);
		CollectionAssert.AreEquivalent(new Dictionary<string, int> { ["LogicalCores"] = 48, ["LogicalCoresActive"] = 32, ["LogicalCoresQueued"] = 8, ["LogicalCoresRemaining"] = 300 }, client.Declared[0].Needs);
		CollectionAssert.AreEquivalent(new Dictionary<string, int> { ["LogicalCores"] = 0, ["LogicalCoresActive"] = 0, ["LogicalCoresQueued"] = 0, ["LogicalCoresRemaining"] = 0 }, client.Declared[1].Needs);
	}

	[TestMethod]
	public async Task RemainingOmittedWhenUnknownAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");

		await session.UpdateDemandAsync(48, 32, 8, null); // UBA binaries too old to report remaining work

		Assert.IsFalse(client.Declared[0].Needs.ContainsKey("LogicalCoresRemaining"));
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task RemainingWorkAloneKeepsReportingAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");

		await session.UpdateDemandAsync(32, 32, 0, 400);
		await session.UpdateDemandAsync(0, 0, 0, 400); // Released its helpers between stages, but work is still coming

		Assert.AreEqual(2, client.Declared.Count);
		Assert.AreEqual(400, client.Declared[1].Needs["LogicalCoresRemaining"]);
		await session.DisposeAsync();
		Assert.AreEqual(3, client.Declared.Count, "Still zeroed on finish, since the last report expected more work");
	}

	[TestMethod]
	public async Task EmptyPoolSendsEmptyStringAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession(null);

		await session.UpdateDemandAsync(10, 0, 0, 10);

		Assert.AreEqual(1, client.Declared.Count);
		Assert.AreEqual("", client.Declared[0].Pool);
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task ZeroNotRepeatedOnFinishAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");

		await session.UpdateDemandAsync(48, 0, 0, 48);
		await session.UpdateDemandAsync(0, 0, 0, 0);
		await session.DisposeAsync();

		Assert.AreEqual(2, client.Declared.Count);
		Assert.AreEqual(0, client.Declared[1].Needs["LogicalCores"]);
	}

	[TestMethod]
	public async Task HeldHelpersStillZeroedOnFinishAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");

		await session.UpdateDemandAsync(48, 0, 0, 48);
		await session.UpdateDemandAsync(0, 16, 0, 0); // Needed drops to zero while a helper is still held
		await session.DisposeAsync();

		Assert.AreEqual(3, client.Declared.Count);
		Assert.AreEqual(0, client.Declared[2].Needs["LogicalCoresActive"]);
	}

	[TestMethod]
	[DataRow(16, 0, 0, DisplayName = "Helpers held")]
	[DataRow(0, 8, 0, DisplayName = "Helpers leased")]
	[DataRow(0, 0, 400, DisplayName = "Work remaining")]
	public async Task ReportWithNoCoresNeededStillReachesZeroAsync(int active, int queued, int remaining)
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");

		await session.UpdateDemandAsync(0, active, queued, remaining);
		await session.UpdateDemandAsync(0, 0, 0, 0); // Everything released, long before the session ends

		Assert.AreEqual(2, client.Declared.Count, "The zero is sent now, not left for the server to expire");
		CollectionAssert.AreEquivalent(new Dictionary<string, int> { ["LogicalCores"] = 0, ["LogicalCoresActive"] = 0, ["LogicalCoresQueued"] = 0, ["LogicalCoresRemaining"] = 0 }, client.Declared[1].Needs);
		await session.DisposeAsync();
		Assert.AreEqual(2, client.Declared.Count, "Nothing more on finish");
	}

	[TestMethod]
	public async Task FirstReportWithLostResponseStillZeroedOnFinishAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		client.LoseNextResponse = true;

		await session.UpdateDemandAsync(48, 0, 0, 48); // Stored by the server, but the client never hears back
		await session.DisposeAsync();

		Assert.AreEqual(2, client.Declared.Count, "Zeroed, since the first report may have landed");
		Assert.AreEqual(0, client.Declared[1].Needs["LogicalCores"]);
	}

	[TestMethod]
	public async Task ZeroAfterUnconfirmedReportIsSentAtOnceAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		client.ServerOrdersResourceNeeds = true; // So nothing can overtake the accepted zero
		client.LoseNextResponse = true;

		await session.UpdateDemandAsync(48, 0, 0, 48); // Stored by the server, but the client never hears back
		await session.UpdateDemandAsync(0, 0, 0, 0); // The work is gone, long before the session ends

		Assert.AreEqual(2, client.Declared.Count, "The zero goes now, not at shutdown");
		Assert.AreEqual(0, client.Declared[1].Needs["LogicalCores"]);
		await session.DisposeAsync();
		Assert.AreEqual(2, client.Declared.Count, "An accepted zero: nothing owed on finish");
	}

	[TestMethod]
	public async Task DemandAfterAnUnconfirmedZeroIsSentAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		await session.UpdateDemandAsync(48, 0, 0, 48);
		client.LoseNextResponse = true;
		await session.UpdateDemandAsync(0, 0, 0, 0); // Stored, but the client never hears back
		await session.UpdateDemandAsync(48, 0, 0, 48); // Same as the last accepted report, but Horde now holds zero

		Assert.AreEqual(3, client.Declared.Count, "Sent rather than suppressed as unchanged");
		Assert.AreEqual(48, client.Stored!["LogicalCores"]);
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task OrderingServerIgnoresAReportWrittenAfterTheFinalZeroAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		client.ServerOrdersResourceNeeds = true;
		session.FinalDemandWait = TimeSpan.Zero;
		session.FinalDemandCancelWait = Timeout.InfiniteTimeSpan;
		TaskCompletionSource gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		client.Gate = gate;

		Task stalled = session.UpdateDemandAsync(48, 0, 0, 48);
		await client.InFlight.Task;
		await session.DisposeAsync(); // Gives up on the stalled report, then sends the zero
		gate.SetResult(); // The server writes the stalled report after all
		await stalled.WaitAsync(TimeSpan.FromSeconds(10));
		await WaitForWritesAsync(client, 2);

		Assert.AreEqual(0, client.Stored!["LogicalCores"], "Numbered before the zero, so the late write is ignored");
	}

	[TestMethod]
	public async Task OlderServerWritingLateIsZeroedAgainOnTheHeartbeatAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool"); // Does not order reports
		ManualTime time = (ManualTime)session.Time;
		TaskCompletionSource gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		client.Gate = gate;
		using CancellationTokenSource timeout = new();

		Task stalled = session.UpdateDemandAsync(48, 0, 0, 48, cancellationToken: timeout.Token);
		await client.InFlight.Task;
		await timeout.CancelAsync(); // The client gives up on it; the server has not
		await stalled;
		await session.UpdateDemandAsync(0, 0, 0, 0);
		Assert.AreEqual(0, client.Stored!["LogicalCores"]);

		gate.SetResult();
		await WaitForWritesAsync(client, 2);
		Assert.AreEqual(48, client.Stored!["LogicalCores"], "The late write overtook the zero");

		time.Advance(TimeSpan.FromSeconds(30));
		await session.UpdateDemandAsync(0, 0, 0, 0);
		Assert.AreEqual(0, client.Stored!["LogicalCores"], "Zeroed again on the heartbeat");

		time.Advance(TimeSpan.FromSeconds(30));
		await session.UpdateDemandAsync(0, 0, 0, 0);
		Assert.AreEqual(3, client.Declared.Count, "Nothing could overtake that zero, so it is not repeated");
		await session.DisposeAsync();
		Assert.AreEqual(3, client.Declared.Count);
	}

	[TestMethod]
	public async Task OrderingServerNeedsNoHeartbeatZeroAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		client.ServerOrdersResourceNeeds = true;
		ManualTime time = (ManualTime)session.Time;
		TaskCompletionSource gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		client.Gate = gate;
		using CancellationTokenSource timeout = new();

		Task stalled = session.UpdateDemandAsync(48, 0, 0, 48, cancellationToken: timeout.Token);
		await client.InFlight.Task;
		await timeout.CancelAsync();
		await stalled;
		await session.UpdateDemandAsync(0, 0, 0, 0);
		gate.SetResult();
		await WaitForWritesAsync(client, 2);
		Assert.AreEqual(0, client.Stored!["LogicalCores"], "The late write is ignored");

		time.Advance(TimeSpan.FromSeconds(30));
		await session.UpdateDemandAsync(0, 0, 0, 0);
		Assert.AreEqual(2, client.Declared.Count, "No repeat needed");
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task OlderServerCanStillOvertakeTheFinalZeroAsync()
	{
		// The limit of a server that ignores sequence numbers: the client sends the zero after giving up on the stalled report, which is never
		// worse than not sending it, but a write the server finishes later still wins until the session expires there
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		session.FinalDemandWait = TimeSpan.Zero;
		session.FinalDemandCancelWait = Timeout.InfiniteTimeSpan;
		TaskCompletionSource gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		client.Gate = gate;

		Task stalled = session.UpdateDemandAsync(48, 0, 0, 48);
		await client.InFlight.Task;
		await session.DisposeAsync();
		Assert.AreEqual(0, client.Stored!["LogicalCores"], "Zeroed when nothing else has been written");
		gate.SetResult();
		await stalled.WaitAsync(TimeSpan.FromSeconds(10));
		await WaitForWritesAsync(client, 2);
		Assert.AreEqual(48, client.Stored!["LogicalCores"]);
	}

	[TestMethod]
	public async Task DemandIsReportedWhileALeaseRequestIsBlockedAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		client.LeaseGate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);

		Task<bool> lease = session.AddWorkerAsync(CancellationToken.None); // Waiting on Horde for a helper
		await session.UpdateDemandAsync(48, 0, 0, 48).WaitAsync(TimeSpan.FromSeconds(10));

		Assert.IsFalse(lease.IsCompleted, "Still waiting for a helper");
		Assert.AreEqual(48, client.Stored!["LogicalCores"], "Demand reached Horde regardless");
		client.LeaseGate.SetResult();
		Assert.IsFalse(await lease);
		await session.DisposeAsync();
	}

	static async Task WaitForWritesAsync(FakeComputeClient client, int count)
	{
		// The late write runs on the thread pool once its gate opens, and signals when it has landed
		while (client.WriteCount < count)
		{
			Assert.IsTrue(await client.Written.WaitAsync(TimeSpan.FromSeconds(30)), $"Only {client.WriteCount} of {count} writes landed");
		}
		Assert.AreEqual(count, client.WriteCount);
	}

	sealed class FakeScheduler : IUbaAgentCoordinatorScheduler
	{
		public double[] Ready { get; set; } = [0, 0, 0, 0]; // Total, cross architecture, cross platform, both
		public double[]? Remaining { get; set; }
		public bool IsEmpty => false;
		public void GetProcessWeightThatCanRunRemotelyNow(out double totalWeight, out double crossArchitecture, out double crossPlatform, out double crossArchAndPlatform)
			=> (totalWeight, crossArchitecture, crossPlatform, crossArchAndPlatform) = (Ready[0], Ready[1], Ready[2], Ready[3]);
		public bool TryGetProcessWeightRemainingRemotely(out double totalWeight, out double crossArchitecture, out double crossPlatform, out double crossArchAndPlatform)
		{
			double[] r = Remaining ?? [0, 0, 0, 0];
			(totalWeight, crossArchitecture, crossPlatform, crossArchAndPlatform) = (r[0], r[1], r[2], r[3]);
			return Remaining != null;
		}
		public bool AddClient(string ip, int port, string crypto = "") => false;
		public bool DisableRemoteExecutionOnAgent(string agentName) => false;
	}

	static (UBAAgentCoordinatorHorde, UBAHordeSession, FakeComputeClient, FakeScheduler, UnrealBuildAcceleratorHordeConfig) CreateCoordinatorTick(int maxCores = 576)
	{
		UnrealBuildAcceleratorHordeConfig config = new() { HordeCluster = "default", HordeMaxCores = maxCores };
		UBAAgentCoordinatorHorde coordinator = new(NullLogger.Instance, new UnrealBuildAcceleratorConfig(), [config]);
		FakeScheduler scheduler = new();
		coordinator._scheduler = scheduler;
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		// A helper of the host's own kind, on every host, so the tick reads the scheduler's total weights
		typeof(UBAHordeSession).GetField("_targetWorkerArchitecture", BindingFlags.Instance | BindingFlags.NonPublic)!.SetValue(session, RuntimeInformation.ProcessArchitecture);
		return (coordinator, session, client, scheduler, config);
	}

	[TestMethod]
	public async Task CoordinatorTickReportsThisSessionsKindOfWorkAsync()
	{
		(UBAAgentCoordinatorHorde coordinator, UBAHordeSession session, FakeComputeClient client, FakeScheduler scheduler, UnrealBuildAcceleratorHordeConfig config) = CreateCoordinatorTick();
		scheduler.Ready = [40.2, 1000, 2000, 3000];
		scheduler.Remaining = [120, 1000, 2000, 3000];

		await coordinator.ReportDemandAsync(session, config, 5);

		CollectionAssert.AreEquivalent(new Dictionary<string, int> { ["LogicalCores"] = 41, ["LogicalCoresActive"] = 0, ["LogicalCoresQueued"] = 0, ["LogicalCoresRemaining"] = 120 }, client.Declared.Single().Needs,
			"Ready and remaining weight of the host's kind, rounded up; not the cross-architecture or cross-platform weight");
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task CoordinatorTickAppliesTheThresholdAndCapAsync()
	{
		(UBAAgentCoordinatorHorde coordinator, UBAHordeSession session, FakeComputeClient client, FakeScheduler scheduler, UnrealBuildAcceleratorHordeConfig config) = CreateCoordinatorTick(maxCores: 64);
		scheduler.Ready = [4, 0, 0, 0]; // Under the threshold: the host runs it
		await coordinator.ReportDemandAsync(session, config, 5);
		Assert.AreEqual(0, client.Declared.Count, "Nothing to report yet");

		scheduler.Ready = [500, 0, 0, 0];
		scheduler.Remaining = [900, 0, 0, 0];
		await coordinator.ReportDemandAsync(session, config, 5);
		Assert.AreEqual(64, client.Declared.Single().Needs["LogicalCores"]);
		Assert.AreEqual(64, client.Declared.Single().Needs["LogicalCoresRemaining"], "Both capped at HordeMaxCores");
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task CoordinatorTickLeavesRemainingOutForOlderUbaAsync()
	{
		(UBAAgentCoordinatorHorde coordinator, UBAHordeSession session, FakeComputeClient client, FakeScheduler scheduler, UnrealBuildAcceleratorHordeConfig config) = CreateCoordinatorTick();
		scheduler.Ready = [16, 0, 0, 0];
		await coordinator.ReportDemandAsync(session, config, 5);
		Assert.IsFalse(client.Declared.Single().Needs.ContainsKey("LogicalCoresRemaining"));
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task CoordinatorTickReportsWhileAllocationIsBlockedAsync()
	{
		(UBAAgentCoordinatorHorde coordinator, UBAHordeSession session, FakeComputeClient client, FakeScheduler scheduler, UnrealBuildAcceleratorHordeConfig config) = CreateCoordinatorTick();
		client.LeaseGate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		scheduler.Ready = [48, 0, 0, 0];
		Task<bool> lease = session.AddWorkerAsync(CancellationToken.None); // The lease tick, waiting on Horde for a helper

		await coordinator.ReportDemandAsync(session, config, 5).WaitAsync(TimeSpan.FromSeconds(10));

		Assert.IsFalse(lease.IsCompleted, "Still waiting for a helper");
		Assert.AreEqual(48, client.Stored!["LogicalCores"], "The demand tick reported regardless");
		client.LeaseGate.SetResult();
		await lease.WaitAsync(TimeSpan.FromSeconds(10));
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task CoordinatorTickSendsNothingOnceTheBuildIsCancelledAsync()
	{
		(UBAAgentCoordinatorHorde coordinator, UBAHordeSession session, FakeComputeClient client, FakeScheduler scheduler, UnrealBuildAcceleratorHordeConfig config) = CreateCoordinatorTick();
		scheduler.Ready = [48, 0, 0, 0];
		coordinator._cancellationToken = new CancellationToken(true);
		await coordinator.ReportDemandAsync(session, config, 5);
		Assert.AreEqual(0, client.Declared.Count, "The session's final zero covers it");
		await session.DisposeAsync();
	}

	sealed class DisposableDemandClient : IComputeClient, IDisposable
	{
		public bool Disposed { get; private set; }
		public void Dispose() => Disposed = true;
		public Task<ClusterId> GetClusterAsync(Requirements? requirements, string? requestId, ConnectionMetadataRequest? connection, ILogger logger, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task<IComputeLease?> TryAssignWorkerAsync(ClusterId? clusterId, Requirements? requirements, string? requestId, ConnectionMetadataRequest? connection, bool? useUbaCache, ILogger logger, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task DeclareResourceNeedsAsync(ClusterId clusterId, string pool, Dictionary<string, int> resourceNeeds, CancellationToken cancellationToken = default) => throw new NotSupportedException();
		public Task<UbaConfig> AllocateUbaCacheServerAsync(ClusterId clusterId, CancellationToken cancellationToken = default) => throw new NotSupportedException();
	}

	[TestMethod]
	public async Task SessionThatFailsToInitialiseDisposesItsDemandClientAsync()
	{
		DisposableDemandClient demandClient = new();
		UnrealBuildAcceleratorHordeConfig config = new() { HordeServer = "http://localhost:1", HordeCondition = "Platform ==" }; // A condition that does not parse

		(UBAHordeSession? session, string _) = await UBAHordeSession.TryCreateHordeSessionAsync(new UnrealBuildAcceleratorConfig(), config, new FakeComputeClient(), "", false, NullLogger.Instance, _ => demandClient);

		Assert.IsNull(session);
		Assert.IsTrue(demandClient.Disposed);
	}

	[TestMethod]
	public async Task FinalZeroThatNeverAnswersDoesNotHoldClosingAsync()
	{
		LevelLogger logger = new();
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool", strict: true, logger: logger);
		await session.UpdateDemandAsync(48, 0, 0, 48);
		client.Gate = new TaskCompletionSource(); // The final zero never gets an answer
		// Its timeout passes at once. ManualTime does not override CreateTimer, so any other timeout would run on the wall clock.
		session.FinalDemandSendTimeout = TimeSpan.Zero;

		await session.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(30));

		Assert.IsTrue(client.InFlight.Task.IsCompleted, "The zero was sent");
		Assert.IsFalse(logger.Levels.Contains(LogLevel.Error), "Horde expires a zero that never lands, so this is not an error");
	}

	[TestMethod]
	public async Task CoordinatorClosesOnceAndClosesSessionsTogetherAsync()
	{
		UnrealBuildAcceleratorHordeConfig[] configs = [new() { HordeCluster = "default" }, new() { HordeCluster = "default" }];
		UBAAgentCoordinatorHorde coordinator = new(NullLogger.Instance, new UnrealBuildAcceleratorConfig(), configs);
		List<FakeComputeClient> clients = [];
		List<TaskCompletionSource> gates = [];
		List<Task<(UBAHordeSession?, string)>> sessions = [];
		foreach (UnrealBuildAcceleratorHordeConfig unused in configs)
		{
			(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
			session.FinalDemandSendTimeout = Timeout.InfiniteTimeSpan;
			await session.UpdateDemandAsync(48, 0, 0, 48);
			gates.Add(new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously));
			client.Gate = gates[^1];
			clients.Add(client);
			sessions.Add(Task.FromResult(((UBAHordeSession?)session, "")));
		}
		coordinator._hordeSessionTasks = sessions.ToArray();
		Timer?[] demandTimers = (Timer?[])typeof(UBAAgentCoordinatorHorde).GetField("_demandTimers", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(coordinator)!;
		Timer demandTimer = new(_ => { }, null, Timeout.Infinite, Timeout.Infinite);
		demandTimers[0] = demandTimer;

		Task first = coordinator.CloseAsync();
		Task second = coordinator.CloseAsync(); // The abort path's second call
		Assert.AreSame(first, second, "Both wait on the one close");
		Assert.IsNull(demandTimers[0]);
		// On this runtime Change returns false once the timer is disposed (ThrowsExactly<ObjectDisposedException> fails here), so no demand tick can start once closing has
		Assert.IsFalse(demandTimer.Change(0, 1000));

		// Both final zeros are in flight together, before either gets an answer
		await Task.WhenAll(clients.Select(x => x.InFlight.Task)).WaitAsync(TimeSpan.FromSeconds(30));
		Assert.IsFalse(first.IsCompleted);
		gates.ForEach(x => x.SetResult());
		await first.WaitAsync(TimeSpan.FromSeconds(30));
		Assert.IsTrue(clients.All(x => x.Stored!["LogicalCores"] == 0));
	}

	[TestMethod]
	public async Task UnconfirmedZeroIsRetriedAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		client.ServerOrdersResourceNeeds = true;
		await session.UpdateDemandAsync(48, 0, 0, 48);
		client.LoseNextResponse = true;
		await session.UpdateDemandAsync(0, 0, 0, 0);
		await session.UpdateDemandAsync(0, 0, 0, 0); // Still owed, so the next tick sends it again

		Assert.AreEqual(3, client.Declared.Count);
		await session.DisposeAsync();
		Assert.AreEqual(3, client.Declared.Count, "Accepted on the retry: nothing owed on finish");
	}

	[TestMethod]
	public async Task FinalZeroNeverOverlapsAStalledReportAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		session.FinalDemandWait = TimeSpan.Zero; // The wait has already run out
		session.FinalDemandCancelWait = Timeout.InfiniteTimeSpan;
		client.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously); // Never answered

		Task stalled = session.UpdateDemandAsync(48, 0, 0, 48);
		await client.InFlight.Task;
		await session.DisposeAsync();
		await stalled.WaitAsync(TimeSpan.FromSeconds(10));

		Assert.AreEqual(1, client.MaxConcurrent, "The zero waited for the cancelled report to unwind");
		Assert.AreEqual(0, client.Declared.Single().Needs["LogicalCores"]);
	}

	[TestMethod]
	public async Task FinalZeroIsSkippedWhileAReportIgnoresCancellationAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		session.FinalDemandWait = TimeSpan.Zero;
		session.FinalDemandCancelWait = TimeSpan.Zero;
		TaskCompletionSource gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		client.Gate = gate;
		client.StallIgnoresCancellation = true;

		Task stalled = session.UpdateDemandAsync(48, 0, 0, 48);
		await client.InFlight.Task;
		await session.DisposeAsync(); // Returns without sending the zero
		gate.SetResult(); // The stalled report finally lands
		await stalled.WaitAsync(TimeSpan.FromSeconds(10));

		Assert.AreEqual(1, client.MaxConcurrent, "Never sent alongside the stalled report");
		Assert.AreEqual(48, client.Declared.Single().Needs["LogicalCores"], "No zero that a server without sequence numbers could see first and then lose to the late report");
	}

	[TestMethod]
	public async Task ReportFailingOnItsDisposedClientIsNotAnErrorAsync()
	{
		LevelLogger logger = new();
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool", strict: true, logger: logger);
		session.FinalDemandWait = TimeSpan.Zero;
		session.FinalDemandCancelWait = TimeSpan.Zero;
		TaskCompletionSource gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		client.Gate = gate;
		client.StallIgnoresCancellation = true;

		Task stalled = session.UpdateDemandAsync(48, 0, 0, 48);
		await client.InFlight.Task;
		await session.DisposeAsync(); // Disposes the demand client under the stalled report
		gate.SetException(new ObjectDisposedException("HttpClient"));
		await stalled.WaitAsync(TimeSpan.FromSeconds(10));

		CollectionAssert.DoesNotContain(logger.Levels, LogLevel.Error);
	}

	[TestMethod]
	public async Task OrderingServerGetsTheZeroAlthoughAReportIsStillRunningAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		client.ServerOrdersResourceNeeds = true;
		session.FinalDemandWait = TimeSpan.Zero;
		session.FinalDemandCancelWait = TimeSpan.Zero;
		session.FinalDemandSendTimeout = Timeout.InfiniteTimeSpan;
		TaskCompletionSource gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		client.Gate = gate;
		client.StallIgnoresCancellation = true;

		Task stalled = session.UpdateDemandAsync(48, 0, 0, 48);
		await client.InFlight.Task;
		await session.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(30)); // Sends the zero although the report is still running
		Assert.AreEqual(0, client.Stored!["LogicalCores"]);

		gate.SetResult(); // The stalled report lands after the zero
		await stalled.WaitAsync(TimeSpan.FromSeconds(10));
		await WaitForWritesAsync(client, 2);
		Assert.AreEqual(0, client.Stored!["LogicalCores"], "Numbered before the zero, so the late write is ignored");
	}

	[TestMethod]
	public async Task UnconfirmedZeroIsSentAgainOnFinishAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");

		await session.UpdateDemandAsync(48, 0, 0, 48);
		client.LoseNextResponse = true;
		await session.UpdateDemandAsync(0, 0, 0, 0); // May or may not have landed
		await session.DisposeAsync();

		Assert.AreEqual(3, client.Declared.Count, "Only an accepted zero lets the final zero be skipped");
		Assert.AreEqual(0, client.Declared[2].Needs["LogicalCores"]);
	}

	[TestMethod]
	public async Task HeartbeatFollowsTheSessionClockAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		ManualTime time = new();
		session.Time = time;

		await session.UpdateDemandAsync(48, 0, 0, 48);
		time.Advance(TimeSpan.FromSeconds(29));
		await session.UpdateDemandAsync(48, 0, 0, 48);
		Assert.AreEqual(1, client.Declared.Count, "Unchanged demand before the heartbeat is not sent");

		time.Advance(TimeSpan.FromSeconds(1));
		await session.UpdateDemandAsync(48, 0, 0, 48);
		Assert.AreEqual(2, client.Declared.Count, "Sent again on the 30 s heartbeat");
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task NothingSentOnFinishWithoutDemandAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		await session.DisposeAsync();
		Assert.AreEqual(0, client.Declared.Count);
	}

	[TestMethod]
	public async Task SessionsInOneProcessReportUnderTheirOwnIdsAsync()
	{
		// Two configs on the same cluster and pool share the process-wide client; demand must still be kept apart
		List<FakeComputeClient> demandClients = [];
		IComputeClient CreateDemandClient(string sessionId)
		{
			FakeComputeClient demandClient = new(sessionId);
			demandClients.Add(demandClient);
			return demandClient;
		}
		(UBAHordeSession first, FakeComputeClient shared) = CreateSession("ubapool", CreateDemandClient);
		(UBAHordeSession second, _) = CreateSession("ubapool", CreateDemandClient);

		await first.UpdateDemandAsync(48, 0, 0, 48);
		await second.UpdateDemandAsync(96, 0, 0, 96);
		await first.DisposeAsync();

		Assert.AreEqual(2, demandClients.Count);
		Assert.AreNotEqual(demandClients[0].SessionId, demandClients[1].SessionId);
		Assert.AreEqual(typeof(UBAHordeSession).GetField("_id", BindingFlags.Instance | BindingFlags.NonPublic)!.GetValue(first)!.ToString(), demandClients[0].SessionId, "Reported under the id its lease requests carry");
		Assert.AreEqual(2, demandClients[0].Declared.Count, "First session reported, then zeroed only itself");
		Assert.AreEqual(96, demandClients[1].Declared.Single().Needs["LogicalCores"], "Second session's demand is untouched");
		Assert.AreEqual(0, shared.Declared.Count, "Nothing goes through the shared client");
		await second.DisposeAsync();
	}

	[TestMethod]
	public async Task FinalZeroWaitsForReportInFlightAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		session.FinalDemandWait = Timeout.InfiniteTimeSpan; // However slow the machine, the wait never runs out here
		TaskCompletionSource gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		client.Gate = gate;

		Task inFlight = session.UpdateDemandAsync(48, 0, 0, 48);
		await client.InFlight.Task; // The report has started and has not landed yet
		Task close = session.DisposeAsync().AsTask();
		Assert.IsFalse(close.IsCompleted, "Closing waits for the report in flight");

		gate.SetResult();
		await Task.WhenAll(inFlight, close);

		Assert.AreEqual(2, client.Declared.Count);
		Assert.AreEqual(48, client.Declared[0].Needs["LogicalCores"]);
		Assert.AreEqual(0, client.Declared[1].Needs["LogicalCores"], "The final zero lands last");
	}

	[TestMethod]
	public async Task CancelledReportIsNotAnErrorAsync()
	{
		LevelLogger logger = new();
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool", strict: true, logger: logger);
		client.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		using CancellationTokenSource buildFinished = new();

		Task inFlight = session.UpdateDemandAsync(48, 0, 0, 48, cancellationToken: buildFinished.Token);
		await client.InFlight.Task;
		await buildFinished.CancelAsync();
		await inFlight;

		CollectionAssert.DoesNotContain(logger.Levels, LogLevel.Error);
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task ServerThatKeepsFailingLogsOneErrorAsync()
	{
		LevelLogger logger = new();
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool", strict: true, logger: logger);
		client.Reject = true;

		for (int i = 0; i < 5; i++)
		{
			await session.UpdateDemandAsync(48, 0, 0, 48);
		}
		Assert.AreEqual(1, logger.Levels.Count(x => x == LogLevel.Error), "Retried every tick, but reported as an error once");

		client.Reject = false;
		await session.UpdateDemandAsync(48, 0, 0, 48);
		client.Reject = true;
		await session.UpdateDemandAsync(0, 0, 0, 0);
		Assert.AreEqual(2, logger.Levels.Count(x => x == LogLevel.Error), "A new failure after a success is an error again");
		client.Reject = false;
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task NothingSentAfterFinishAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");

		await session.UpdateDemandAsync(48, 0, 0, 48);
		await session.DisposeAsync();
		await session.UpdateDemandAsync(64, 0, 0, 64); // A coordinator tick that raced the close

		Assert.AreEqual(2, client.Declared.Count);
		Assert.AreEqual(0, client.Declared[^1].Needs["LogicalCores"]);
	}

	[TestMethod]
	public async Task OverlappingReportIsSkippedAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		TaskCompletionSource gate = new(TaskCreationOptions.RunContinuationsAsynchronously);
		client.Gate = gate;

		Task inFlight = session.UpdateDemandAsync(48, 0, 0, 48);
		await client.InFlight.Task;
		await session.UpdateDemandAsync(96, 0, 0, 96); // The next tick while the first report is still in flight
		gate.SetResult();
		await inFlight;

		Assert.AreEqual(48, client.Declared.Single().Needs["LogicalCores"], "Skipped, not queued behind it; the next tick reports again");
		await session.DisposeAsync();
	}

	[TestMethod]
	public async Task ServerRejectingReportsDoesNotAffectTheBuildAsync()
	{
		(UBAHordeSession session, FakeComputeClient client) = CreateSession("ubapool");
		client.Reject = true;

		await session.UpdateDemandAsync(48, 0, 0, 48); // Must not throw: demand is advisory
		await session.UpdateDemandAsync(48, 0, 0, 48);
		Assert.AreEqual(0, client.Declared.Count);

		client.Reject = false; // Server upgraded or back up
		await session.UpdateDemandAsync(48, 0, 0, 48);
		Assert.AreEqual(1, client.Declared.Count, "A rejected report was not recorded as sent, so the same demand goes again");

		client.Reject = true;
		await session.DisposeAsync(); // Closing still completes
	}
}
