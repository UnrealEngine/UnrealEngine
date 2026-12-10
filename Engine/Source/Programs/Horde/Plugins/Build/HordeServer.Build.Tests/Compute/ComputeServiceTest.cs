// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using System.Diagnostics.Metrics;
using System.Net;
using System.Security.Claims;
using System.Text.RegularExpressions;
using EpicGames.Horde.Agents;
using EpicGames.Horde.Agents.Pools;
using EpicGames.Horde.Compute;
using EpicGames.Horde.Users;
using HordeServer.Acls;
using HordeServer.Agents;
using HordeServer.Compute;
using HordeServer.Plugins;
using HordeServer.Server;
using HordeServer.Utilities;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;
using StackExchange.Redis;

namespace HordeServer.Tests.Compute
{
	[TestClass]
	public class ComputeServiceTest : BuildTestSetup
	{
		private class StubMessageHandler(HttpStatusCode statusCode, string content) : HttpMessageHandler
		{
			private string Content { get; set; } = content;
			protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			{
				return Task.FromResult(new HttpResponseMessage(statusCode) { Content = new StringContent(Content) });
			}
		}
		
		private readonly ClusterId _cluster1 = new("cluster1");
		private readonly AclClaimConfig _claimConfig = new (HordeClaimTypes.User, "some.user");
		private readonly AclConfig _ubaCacheReadAcl;
		private readonly AclConfig _ubaCacheWriteAcl;
		private readonly AclConfig _ubaCacheReadWriteAcl;
		private readonly ClaimsPrincipal _user;
		private readonly UbaComputeClusterConfig _uccc = new() { CacheEndpoint = "1.2.3.4:3333", CacheHttpEndpoint = "1.2.3.4:4444", CacheHttpCrypto = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" };
		
		public ComputeServiceTest()
		{
			_user = new ClaimsPrincipal(new ClaimsIdentity(new List<Claim> { _claimConfig.ToClaim() }, "TestAuthType"));
			_ubaCacheReadAcl = new AclConfig { Entries = [new AclEntryConfig(_claimConfig, [ComputeAclAction.UbaCacheRead])] };
			_ubaCacheWriteAcl = new AclConfig { Entries = [new AclEntryConfig(_claimConfig, [ComputeAclAction.UbaCacheWrite])] };
			_ubaCacheReadWriteAcl = new AclConfig { Entries = [new AclEntryConfig(_claimConfig, [ComputeAclAction.UbaCacheRead, ComputeAclAction.UbaCacheWrite])] };
		}
		
		#region Resource needs
		[TestMethod]
		public async Task ResourceNeedsMetricAsync()
		{
			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster1"), "session1", "pool1", new() { { "cpu", 101 }, { "ram", 1000 } });
			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster1"), "session1", "pool1", new() { { "cpu", 102 }, { "ram", 1001 } });
			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster1"), "session2", "pool1", new() { { "cpu", 210 }, { "ram", 1100 } });
			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster1"), "session2", "pool1", new() { { "cpu", 220 }, { "ram", 1200 } });

			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster1"), "session1", "pool2", new() { { "cpu", 301 }, { "ram", 1300 } });
			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster1"), "session2", "pool2", new() { { "cpu", 410 }, { "ram", 1400 } });

			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster2"), "session1", "pool1", new() { { "cpu", 20 }, { "ram", 4000 } });
			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster2"), "session2", "pool1", new() { { "cpu", 30 }, { "ram", 5500 } });

			List<Measurement<int>> measurements = await ComputeService.CalculateResourceNeedsAsync();
			Assert.AreEqual(6, measurements.Count);
			AssertContainsMeasurement(measurements, 322, "cpu", "cluster1", "pool1");
			AssertContainsMeasurement(measurements, 2201, "ram", "cluster1", "pool1");
			AssertContainsMeasurement(measurements, 711, "cpu", "cluster1", "pool2");
			AssertContainsMeasurement(measurements, 2700, "ram", "cluster1", "pool2");
			AssertContainsMeasurement(measurements, 50, "cpu", "cluster2", "pool1");
			AssertContainsMeasurement(measurements, 9500, "ram", "cluster2", "pool1");
		}

		[TestMethod]
		public async Task ResourceNeedsAreReplacedAsync()
		{
			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster1"), "session1", "pool1", new() { { "cpu", 1 }, { "ram", 5 } });
			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster1"), "session1", "pool1", new() { { "cpu", 10 }, { "ram", 50 } });
			List<ComputeService.SessionResourceNeeds> result = await ComputeService.GetResourceNeedsAsync();
			Assert.AreEqual(1, result.Count);
			Assert.AreEqual(10, result[0].ResourceNeeds["cpu"]);
			Assert.AreEqual(50, result[0].ResourceNeeds["ram"]);
		}

		[TestMethod]
		public async Task ResourceNeedsAreRemovedWhenOutdatedAsync()
		{
			await ComputeService.SetResourceNeedsAsync(new ClusterId("cluster1"), "session1", "pool1", new() { { "cpu", 1 }, { "ram", 5 } });
			Assert.AreEqual(1, (await ComputeService.GetResourceNeedsAsync()).Count);

			await Clock.AdvanceAsync(TimeSpan.FromMinutes(6));
			Assert.AreEqual(0, (await ComputeService.GetResourceNeedsAsync()).Count);
		}

		static Dictionary<string, int> Demand(int needed, int active = 0, int queued = 0, int? remaining = null)
		{
			Dictionary<string, int> demand = new() { ["LogicalCores"] = needed, ["LogicalCoresActive"] = active, ["LogicalCoresQueued"] = queued };
			if (remaining != null)
			{
				demand["LogicalCoresRemaining"] = remaining.Value;
			}
			return demand;
		}

		void SetClusterConfig(ComputeClusterConfig cluster)
		{
			IOptionsMonitor<ComputeConfig> computeConfig = ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeConfig>>();
			computeConfig.CurrentValue.Clusters = [cluster];
			computeConfig.CurrentValue.PostLoad(new PluginConfigOptions(ConfigVersion.Latest, Enumerable.Empty<IPluginConfig>(), new AclConfig()));
		}

		void SetDemandCaps(int? perSession, int? perUser)
			=> SetClusterConfig(new ComputeClusterConfig { Id = _cluster1, MaxDemandPerSession = perSession, MaxDemandPerUser = perUser });

		async Task<ComputeDemand> GetSingleDemandAsync()
		{
			List<ComputeDemand> demand = await ComputeService.GetComputeDemandAsync();
			Assert.AreEqual(1, demand.Count);
			return demand[0];
		}

		[TestMethod]
		public async Task PerUserCapNeverPushesDecayedBelowNeedAsync()
		{
			SetDemandCaps(null, 100);
			UserId user = UserId.Parse("63f7d3525119b9aa4c0f0001");
			// One session decays at 100 cores in pool1 while waiting on 10; the same user's other session needs 90 more in pool2
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(100, remaining: 100), user);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(10, remaining: 100), user);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(1)); // session1 has waited longest, so it takes the user's allowance first
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool2", Demand(100), user);

			List<ComputeDemand> demand = await ComputeService.GetComputeDemandAsync();
			ComputeDemand pool1 = demand.Single(x => x.Pool == "pool1");
			ComputeDemand pool2 = demand.Single(x => x.Pool == "pool2");
			Assert.AreEqual(90, pool2.CoresNeeded); // What the user's allowance leaves after session1's need
			Assert.AreEqual(90, pool2.CoresDecayed, "Never below need");
			Assert.AreEqual(10, pool1.CoresDecayed, "Both needs fill the cap, leaving nothing for session1's decay");
			Assert.AreEqual(100, pool1.CoresDecayed + pool2.CoresDecayed, "The user's total stays within the cap");
		}

		[TestMethod]
		public async Task PerUserCapKeepsCoresASessionHoldsAsync()
		{
			SetDemandCaps(null, 100);
			UserId user = UserId.Parse("63f7d3525119b9aa4c0f0001");
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(40, active: 40), user); // Covered, helpers busy
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool2", Demand(100), user); // Waiting

			List<ComputeDemand> demand = await ComputeService.GetComputeDemandAsync();
			Assert.AreEqual(40, demand.Single(x => x.Pool == "pool1").CoresDecayed, "The waiting session does not take the covered one's cores");
			Assert.AreEqual(60, demand.Single(x => x.Pool == "pool2").CoresNeeded);
		}

		[TestMethod]
		public async Task StoredRecordWithNullResourceNeedsIsReadAsEmptyAsync()
		{
			// Older servers stored a request's explicit "resourceNeeds": null
			ComputeService.SessionResourceNeeds legacy = new(Clock.UtcNow, _cluster1.ToString(), "session1", "pool1", null!);
			await GetRedisServiceSingleton().GetDatabase().HashSetAsync("compute/resource-needs", legacy.GetRedisHashKey(), legacy.Serialize());

			Assert.AreEqual(0, (await GetSingleDemandAsync()).CoresNeeded);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(8));
			Assert.AreEqual(8, (await GetSingleDemandAsync()).CoresNeeded);
		}

		[TestMethod]
		public async Task NumberedReportsWithoutAWriterAreNotOrderedAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(40), sequence: Int64.MaxValue);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(60), sequence: 1);
			Assert.AreEqual(60, (await GetSingleDemandAsync()).CoresNeeded);
		}

		[TestMethod]
		public async Task PerUserCapLeavesDecayTheAllowanceAfterNeedsAsync()
		{
			SetDemandCaps(null, 150);
			UserId user = UserId.Parse("63f7d3525119b9aa4c0f0001");
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(100, remaining: 100), user);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(10, remaining: 100), user);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(1));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool2", Demand(90), user);

			List<ComputeDemand> demand = await ComputeService.GetComputeDemandAsync();
			Assert.AreEqual(60, demand.Single(x => x.Pool == "pool1").CoresDecayed, "10 needed plus the 50 the two needs leave of the cap");
			Assert.AreEqual(90, demand.Single(x => x.Pool == "pool2").CoresDecayed);
		}

		[TestMethod]
		public async Task ReportDroppedAfterRepeatedConflictsReturnsFalseAsync()
		{
			// Another report of the session lands between every read and write
			bool inHook = false;
			int competing = 0;
			ComputeService.OnResourceNeedsReadForTest = async () =>
			{
				if (inHook)
				{
					return;
				}
				inHook = true;
				Assert.IsTrue(await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(200 + ++competing)));
				inHook = false;
			};

			Assert.IsFalse(await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(10), sequence: 1, writerId: "client"));
			Assert.AreEqual(5, competing, "Retried up to the attempt limit");
			Assert.AreEqual(205, (await GetSingleDemandAsync()).CoresNeeded, "The dropped report wrote nothing; the client resends it");
		}

		[TestMethod]
		public async Task UnnumberedReportIsWrittenAsItIsAfterRepeatedConflictsAsync()
		{
			bool inHook = false;
			int competing = 0;
			ComputeService.OnResourceNeedsReadForTest = async () =>
			{
				if (!inHook)
				{
					inHook = true;
					await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(200 + ++competing));
					inHook = false;
				}
			};

			// An older client never resends a report that was not accepted, so it is written regardless, with nothing carried from an earlier read
			Assert.IsTrue(await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(10)));
			ComputeService.OnResourceNeedsReadForTest = null;
			ComputeDemand demand = await GetSingleDemandAsync();
			Assert.AreEqual(10, demand.CoresNeeded);
			Assert.AreEqual(10, demand.CoresDecayed, "Its own need, not decay carried from the 205-core read it lost the race to");
		}

		[TestMethod]
		public async Task ExpiredNumberedSessionStillIgnoresALateOlderReportAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0), sequence: 5, writerId: "client"); // The final zero
			await Clock.AdvanceAsync(TimeSpan.FromMinutes(3)); // Expired
			Assert.AreEqual(0, (await ComputeService.GetResourceNeedsAsync()).Count, "No longer counted");

			// A report numbered before the zero, delivered more than 2 minutes late
			Assert.IsTrue(await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(48), sequence: 4, writerId: "client"));
			Assert.AreEqual(0, (await ComputeService.GetResourceNeedsAsync()).Count, "Still compared with the expired zero, so ignored");

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(16), sequence: 6, writerId: "client");
			Assert.AreEqual(16, (await GetSingleDemandAsync()).CoresNeeded, "A newer report is stored as usual");
		}

		[TestMethod]
		public async Task ExpiredSessionsAreDeletedOnceTheirNumberingIsNoLongerNeededAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "numbered", "pool1", Demand(8), sequence: 5, writerId: "client");
			await ComputeService.SetResourceNeedsAsync(_cluster1, "unnumbered", "pool1", Demand(8));
			await Clock.AdvanceAsync(TimeSpan.FromMinutes(3));
			await ComputeService.GetResourceNeedsAsync();
			StackExchange.Redis.HashEntry[] left = await GetRedisServiceSingleton().GetDatabase().HashGetAllAsync("compute/resource-needs");
			CollectionAssert.AreEqual(new[] { "numbered" }, left.Select(x => ComputeService.SessionResourceNeeds.Deserialize(x.Value.ToString()).SessionId).ToArray(), "The unnumbered one goes at once");

			await Clock.AdvanceAsync(ComputeService.ResourceNeedsNumberingRetention);
			await ComputeService.GetResourceNeedsAsync();
			Assert.AreEqual(0, (await GetRedisServiceSingleton().GetDatabase().HashGetAllAsync("compute/resource-needs")).Length);
		}

		[TestMethod]
		public async Task OneCleanupKeepsReportsThatLandedAndDeletesTheRestAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(48));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(16));
			await Clock.AdvanceAsync(TimeSpan.FromMinutes(3)); // Both expired
			ComputeService.OnExpiredResourceNeedsFoundForTest = async () =>
			{
				ComputeService.OnExpiredResourceNeedsFoundForTest = null;
				await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(8)); // session1 reports again meanwhile
			};
			await ComputeService.GetResourceNeedsAsync();

			List<ComputeService.SessionResourceNeeds> left = await ComputeService.GetResourceNeedsAsync();
			Assert.AreEqual("session1", left.Single().SessionId, "session2 deleted, session1's new report kept");
			Assert.AreEqual(8, left.Single().CoresNeeded);
		}

		[TestMethod]
		public async Task OverlappingReportKeepsDecayPeakAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(100));

			// A second report of the same session lands between this report's read and write
			ComputeService.OnResourceNeedsReadForTest = async () =>
			{
				ComputeService.OnResourceNeedsReadForTest = null;
				await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(200));
			};
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(10));

			Assert.AreEqual(200, (await GetSingleDemandAsync()).CoresDecayed, "The 200-core peak survives the overlapping write");
		}

		[TestMethod]
		public async Task ReportArrivingAfterANewerOneIsIgnoredAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0), sequence: 2, writerId: "client"); // The final zero
			Assert.IsTrue(await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(100), sequence: 1, writerId: "client"), "Accepted, so the client does not resend it");
			ComputeDemand demand = await GetSingleDemandAsync();
			Assert.AreEqual(0, demand.CoresNeeded, "The stalled report did not bring the finished session back");
			Assert.AreEqual(0, demand.CoresDecayed);

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(40), sequence: 3, writerId: "client");
			Assert.AreEqual(40, (await GetSingleDemandAsync()).CoresNeeded, "Newer reports still land");
		}

		[TestMethod]
		public async Task ExpiryCleanupKeepsAReportThatLandedSinceAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(48), sequence: 1, writerId: "client");
			await Clock.AdvanceAsync(TimeSpan.FromMinutes(3) + ComputeService.ResourceNeedsNumberingRetention); // Expired, and its numbering no longer kept

			// The session's final zero lands between cleanup reading the expired report and deleting it
			ComputeService.OnExpiredResourceNeedsFoundForTest = async () =>
			{
				ComputeService.OnExpiredResourceNeedsFoundForTest = null;
				await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0), sequence: 3, writerId: "client");
			};
			await ComputeService.GetResourceNeedsAsync();

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(100), sequence: 2, writerId: "client"); // A late report sent before the zero
			Assert.AreEqual(0, (await GetSingleDemandAsync()).CoresNeeded, "The zero survived cleanup, so the late report is still ignored");
		}

		[TestMethod]
		public async Task ANewWriterOfAReusedSessionIdIsStoredAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "job-step-session", "pool1", Demand(40), sequence: 5, writerId: "client-a");
			// A new client for the same job step reuses the session id, and its numbering starts again
			await ComputeService.SetResourceNeedsAsync(_cluster1, "job-step-session", "pool1", Demand(60), sequence: 1, writerId: "client-b");
			Assert.AreEqual(60, (await GetSingleDemandAsync()).CoresNeeded, "Stored, not ignored as older than client-a's report");

			await ComputeService.SetResourceNeedsAsync(_cluster1, "job-step-session", "pool1", Demand(10), sequence: 1, writerId: "client-b");
			Assert.AreEqual(60, (await GetSingleDemandAsync()).CoresNeeded, "Within one writer, an older or repeated number is still ignored");
		}

		[TestMethod]
		public async Task OtherSessionsWritingNeverForceARetryAsync()
		{
			int reads = 0;
			ComputeService.OnResourceNeedsReadForTest = async () =>
			{
				if (++reads == 1)
				{
					await ComputeService.SetResourceNeedsAsync(_cluster1, "other-session", "pool1", Demand(8)); // Lands between this report's read and write
				}
			};
			Assert.IsTrue(await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(40)));
			ComputeService.OnResourceNeedsReadForTest = null;
			Assert.AreEqual(2, reads, "One read for this report and one for the other session's; no retry of this one");
		}

		[TestMethod]
		public async Task DemandGaugesAreExportedThroughTheMeterAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(40, active: 16));
			await ComputeService.RefreshDemandGaugesAsync();

			using MetricRecorder recorder = new(Meter, "horde.compute.demand.");
			recorder.RecordObservableInstruments();
			Dictionary<string, double> exported = new[] { "coresNeeded", "coresDecayed", "coresGranted", "queueDepth", "oldestWaitSeconds" }
				.SelectMany(x => recorder.Get($"horde.compute.demand.{x}")).Where(x => x.GetTag("pool") == "pool1").ToDictionary(x => x.Name, x => x.Value);

			Assert.AreEqual(40, exported["horde.compute.demand.coresNeeded"]);
			Assert.AreEqual(40, exported["horde.compute.demand.coresDecayed"]);
			Assert.AreEqual(16, exported["horde.compute.demand.coresGranted"]);
			Assert.AreEqual(24, exported["horde.compute.demand.queueDepth"]);
			Assert.IsTrue(exported.ContainsKey("horde.compute.demand.oldestWaitSeconds"));
		}

		[TestMethod]
		public async Task ReportsWithoutSequenceAreAlwaysStoredAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(40), sequence: 5, writerId: "client");
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(60)); // An older client numbers nothing
			Assert.AreEqual(60, (await GetSingleDemandAsync()).CoresNeeded);
		}

		[TestMethod]
		public async Task CoreSumsDoNotOverflowAsync()
		{
			SetDemandCaps(null, null);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(Int32.MaxValue, active: Int32.MaxValue, queued: Int32.MaxValue));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(Int32.MaxValue));

			ComputeDemand demand = await GetSingleDemandAsync();
			Assert.AreEqual(2L * Int32.MaxValue, demand.CoresNeeded);
			Assert.AreEqual(2L * Int32.MaxValue, demand.CoresDecayed);
			Assert.AreEqual(2L * Int32.MaxValue, demand.CoresGranted);
			Assert.AreEqual((long)Int32.MaxValue, demand.QueueDepth); // Only session2's need is uncovered
		}

		[TestMethod]
		public async Task DemandGaugesReportZeroAfterSessionsExpireAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(40));
			await ComputeService.RefreshDemandGaugesAsync();
			Assert.AreEqual(40, ComputeService.DemandGaugeValues.Single().CoresNeeded);

			await Clock.AdvanceAsync(TimeSpan.FromMinutes(3)); // The report expires
			await ComputeService.RefreshDemandGaugesAsync();
			ComputeDemand zero = ComputeService.DemandGaugeValues.Single();
			Assert.AreEqual("pool1", zero.Pool);
			Assert.AreEqual(0, zero.CoresNeeded + zero.CoresDecayed + zero.CoresGranted + zero.QueueDepth, "Reports zero rather than its last value");

			await Clock.AdvanceAsync(TimeSpan.FromMinutes(61));
			await ComputeService.RefreshDemandGaugesAsync();
			Assert.AreEqual(0, ComputeService.DemandGaugeValues.Count, "Dropped an hour after the pool was last seen");
		}

		[TestMethod]
		public async Task ReportWithOnlyLogicalCoresStillCountsAsync()
		{
			// Clients older than the demand contract report LogicalCores alone, without active, queued or remaining cores
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", new() { ["LogicalCores"] = 64, ["ram"] = 1000 });
			ComputeDemand demand = await GetSingleDemandAsync();
			Assert.AreEqual(64, demand.CoresNeeded);
			Assert.AreEqual(64, demand.CoresDecayed);
			Assert.AreEqual(0, demand.CoresGranted);
			Assert.AreEqual(64, demand.QueueDepth);

			// Without an active key a zero is not read as a finished session, so its demand decays rather than dropping
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", new() { ["LogicalCores"] = 0 });
			Assert.AreEqual(64, (await GetSingleDemandAsync()).CoresDecayed);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(60));
			Assert.AreEqual(32, (await GetSingleDemandAsync()).CoresDecayed);
		}

		[TestMethod]
		public async Task DemandSumsSessionsAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(10));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(10));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session3", "pool1", Demand(10));

			ComputeDemand demand = await GetSingleDemandAsync();
			Assert.AreEqual(_cluster1, demand.ClusterId);
			Assert.AreEqual("pool1", demand.Pool);
			Assert.AreEqual(30, demand.CoresNeeded);
			Assert.AreEqual(0, demand.CoresGranted);
			Assert.AreEqual(30, demand.QueueDepth);
		}

		[TestMethod]
		public async Task DemandQueueDepthExcludesGrantedCoresAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(48, active: 32, queued: 8));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(16, active: 32)); // Holding more than it needs never offsets another session's queue

			ComputeDemand demand = await GetSingleDemandAsync();
			Assert.AreEqual(64, demand.CoresNeeded);
			Assert.AreEqual(72, demand.CoresGranted);
			Assert.AreEqual(8, demand.QueueDepth);
		}

		[TestMethod]
		public async Task DemandPerSessionCapDefaultsTo576Async()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(1000));
			Assert.AreEqual(576, (await GetSingleDemandAsync()).CoresNeeded);
		}

		[TestMethod]
		public async Task DemandNullCapsCountAllDemandAsync()
		{
			SetDemandCaps(null, null);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(1000), UserId.Anonymous);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(1000), UserId.Anonymous);
			Assert.AreEqual(2000, (await GetSingleDemandAsync()).CoresNeeded);
		}

		[TestMethod]
		public async Task DemandPerUserCapAsync()
		{
			SetDemandCaps(null, 20);
			UserId userA = UserId.Parse("63f7d3525119b9aa4c0f0001");
			UserId userB = UserId.Parse("63f7d3525119b9aa4c0f0002");
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(15), userA);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool2", Demand(15), userA); // The cap spans pools
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session3", "pool1", Demand(15), userB);

			List<ComputeDemand> demand = await ComputeService.GetComputeDemandAsync();
			Assert.AreEqual(35, demand.Sum(x => x.CoresNeeded));
			Assert.AreEqual(35, demand.Sum(x => x.QueueDepth));
		}

		[TestMethod]
		public async Task DemandRisesAtOnceAndDecaysByHalfLifeAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(10));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(100));
			Assert.AreEqual(100, (await GetSingleDemandAsync()).CoresDecayed);

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(16, active: 16)); // Still holding a helper
			ComputeDemand demand = await GetSingleDemandAsync();
			Assert.AreEqual(16, demand.CoresNeeded);
			Assert.AreEqual(100, demand.CoresDecayed);
			Assert.AreEqual(0, demand.QueueDepth, "Queue depth uses current demand");

			await Clock.AdvanceAsync(TimeSpan.FromSeconds(60));
			Assert.AreEqual(50, (await GetSingleDemandAsync()).CoresDecayed, "Decays between reports");

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(16, active: 16));
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(60));
			Assert.AreEqual(25, (await GetSingleDemandAsync()).CoresDecayed, "Decay carries across reports");

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(40));
			Assert.AreEqual(40, (await GetSingleDemandAsync()).CoresDecayed, "Never below current demand");
		}

		[TestMethod]
		public async Task DemandDecayIsCappedByRemainingWorkAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(84, remaining: 383));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0, remaining: 300)); // A gate is running with work behind it
			Assert.AreEqual(84, (await GetSingleDemandAsync()).CoresDecayed);

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0, remaining: 50)); // Less left than is held
			Assert.AreEqual(50, (await GetSingleDemandAsync()).CoresDecayed);

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0, remaining: 0)); // Done
			Assert.AreEqual(0, (await GetSingleDemandAsync()).CoresDecayed);
		}

		[TestMethod]
		public async Task DemandHoldsWhileRemainingWorkCoversItAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(100, remaining: 400));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0, remaining: 300));
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(60));
			Assert.AreEqual(100, (await GetSingleDemandAsync()).CoresDecayed, "Holds between reports");

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0, remaining: 300));
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(60));
			Assert.AreEqual(100, (await GetSingleDemandAsync()).CoresDecayed, "Holds across reports");

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(10, active: 10));
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(60));
			Assert.AreEqual(50, (await GetSingleDemandAsync()).CoresDecayed, "Decays once remaining work is no longer reported");
		}

		[TestMethod]
		public async Task DemandDecayOffWithZeroHalfLifeAsync()
		{
			SetClusterConfig(new ComputeClusterConfig { Id = _cluster1, DemandDecayHalfLifeSeconds = 0 });
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(100, remaining: 400));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0, remaining: 300));
			Assert.AreEqual(0, (await GetSingleDemandAsync()).CoresDecayed);
		}

		[TestMethod]
		public async Task DemandDecayIsCappedLikeDemandAsync()
		{
			SetDemandCaps(null, 20);
			UserId user = UserId.Parse("63f7d3525119b9aa4c0f0001");
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(15), user);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(15), user);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(1, active: 1), user);
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(1, active: 1), user);
			Assert.AreEqual(20, (await GetSingleDemandAsync()).CoresDecayed);
		}

		[TestMethod]
		public async Task FinishedSessionDropsAtOnceAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(100, active: 64));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(0)); // Needs, holds and expects nothing
			Assert.AreEqual(0, (await GetSingleDemandAsync()).CoresDecayed, "A finished session's helpers serve other sessions; decaying it would count them twice");

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(100, active: 64));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(0, remaining: 200)); // Released its helpers, but more work is coming
			Assert.AreEqual(100, (await GetSingleDemandAsync()).CoresDecayed, "Not finished while remaining work is reported");
		}

		[TestMethod]
		public void DemandLoadsRecordsWithoutUserOrWait()
		{
			ComputeService.SessionResourceNeeds srn = ComputeService.SessionResourceNeeds.Deserialize(
				"{\"Timestamp\":\"2026-01-01T00:00:00Z\",\"ClusterId\":\"cluster1\",\"SessionId\":\"s\",\"Pool\":\"pool1\",\"ResourceNeeds\":{\"LogicalCores\":12}}");
			Assert.IsNull(srn.UserId);
			Assert.IsNull(srn.WaitingSince);
			Assert.AreEqual(12, srn.CoresNeeded);
			StringAssert.DoesNotMatch(srn.Serialize(), new Regex("CoresNeeded|CoresGranted"));
		}

		[TestMethod]
		public async Task DemandExpiresAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(10));
			await Clock.AdvanceAsync(TimeSpan.FromMinutes(3));
			Assert.AreEqual(0, (await ComputeService.GetComputeDemandAsync()).Count);
		}

		[TestMethod]
		public async Task DemandOldestWaitTracksUncoveredDemandAsync()
		{
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(16));
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(30));
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(32, queued: 16)); // Still waiting
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(8)); // Starts waiting now
			Assert.AreEqual(TimeSpan.FromSeconds(30), (await GetSingleDemandAsync()).OldestWait);

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(32, active: 32)); // Covered
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(TimeSpan.FromSeconds(10), (await GetSingleDemandAsync()).OldestWait);

			await ComputeService.SetResourceNeedsAsync(_cluster1, "session1", "pool1", Demand(48, active: 32)); // Waits again, from now
			await ComputeService.SetResourceNeedsAsync(_cluster1, "session2", "pool1", Demand(8, active: 8));
			Assert.AreEqual(TimeSpan.Zero, (await GetSingleDemandAsync()).OldestWait);
		}

		[TestMethod]
		public async Task DeniedRequestAsync()
		{
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);

			List<ComputeService.RequestInfo> ids = await ComputeService.GetUnservedRequestsAsync();
			Assert.AreEqual(1, ids.Count);
		}

		[TestMethod]
		public async Task AcceptedRequestAsync()
		{
			await ComputeService.LogRequestAsync(AllocationOutcome.Accepted, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Accepted, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Accepted, "req2", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);

			List<ComputeService.RequestInfo> ids = await ComputeService.GetUnservedRequestsAsync();
			Assert.AreEqual(0, ids.Count);
		}

		[TestMethod]
		public async Task DeniedThenAcceptedRequestAsync()
		{
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Accepted, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);

			List<ComputeService.RequestInfo> ids = await ComputeService.GetUnservedRequestsAsync();
			Assert.AreEqual(0, ids.Count);
		}

		[TestMethod]
		public async Task OnlyIncludeLastMinuteAsync()
		{
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromMinutes(61));
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req2", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);

			List<ComputeService.RequestInfo> ids = await ComputeService.GetUnservedRequestsAsync();
			Assert.AreEqual(1, ids.Count);
			Assert.AreEqual("req2", ids[0].RequestId);
		}

		[TestMethod]
		public async Task ComplexAsync()
		{
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req2", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req1", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req2", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Denied, "req3", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);
			await Clock.AdvanceAsync(TimeSpan.FromSeconds(5));
			await ComputeService.LogRequestAsync(AllocationOutcome.Accepted, "req2", new Requirements { Pool = "pool1" }, null, Tracer.CurrentSpan);

			List<ComputeService.RequestInfo> ids = await ComputeService.GetUnservedRequestsAsync();
			CollectionAssert.AreEquivalent(new List<string> { "req1", "req3" }, ids.Select(x => x.RequestId).ToList());
		}

		[TestMethod]
		public void SerializeRequestInfo()
		{
			{
				ComputeService.RequestInfo req = new(DateTimeOffset.UnixEpoch, AllocationOutcome.Accepted, "reqId1", "pool1", "parent1");
				string serialized = req.Serialize();
				ComputeService.RequestInfo deserialized = ComputeService.RequestInfo.Deserialize(serialized)!;
				Assert.AreEqual(DateTimeOffset.UnixEpoch, deserialized!.Timestamp);
				Assert.AreEqual(AllocationOutcome.Accepted, deserialized.Outcome);
				Assert.AreEqual("reqId1", deserialized.RequestId);
				Assert.AreEqual("pool1", deserialized.Pool);
				Assert.AreEqual("parent1", deserialized.ParentLeaseId);
			}

			{
				ComputeService.RequestInfo req = new(DateTimeOffset.UnixEpoch, AllocationOutcome.Accepted, "reqId1", "pool1", null);
				string serialized = req.Serialize();
				ComputeService.RequestInfo deserialized = ComputeService.RequestInfo.Deserialize(serialized)!;
				Assert.IsNull(deserialized.ParentLeaseId);
			}
		}

		[TestMethod]
		public void GroupByPoolAndCount()
		{
			List<ComputeService.RequestInfo> ris = new()
			{
				new ComputeService.RequestInfo(DateTimeOffset.UnixEpoch, AllocationOutcome.Denied, "reqId1", "poolA", null),
				new ComputeService.RequestInfo(DateTimeOffset.UnixEpoch, AllocationOutcome.Denied, "reqId2", "poolA", null),
				new ComputeService.RequestInfo(DateTimeOffset.UnixEpoch, AllocationOutcome.Denied, "reqId3", "poolA", null),
				new ComputeService.RequestInfo(DateTimeOffset.UnixEpoch, AllocationOutcome.Denied, "reqId4", "poolB", null),
				new ComputeService.RequestInfo(DateTimeOffset.UnixEpoch, AllocationOutcome.Denied, "reqId4", "poolB", null),
			};
			Dictionary<string, int> result = ComputeService.GroupByPoolAndCount(ris);
			Assert.AreEqual(3, result["poolA"]);
			Assert.AreEqual(2, result["poolB"]);
		}
		#endregion Resource needs

		[TestMethod]
		public async Task PoolNameTemplatingAsync()
		{
			IOptionsMonitor<ComputeConfig> computeConfig = ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeConfig>>();
			computeConfig.CurrentValue.Networks = new List<NetworkConfig>
			{
				new() { CidrBlock = "12.0.0.0/16", Id = "myNetworkId", ComputeId = "myComputeId" }
			};

			IPAddress ip = IPAddress.Parse("12.0.10.30");
			List<string> props = new() { "ComputeIp=11.0.0.1", "ComputePort=5000" };
			IAgent agent1 = await CreateAgentAsync(new PoolId("foo"), properties: props);
			IAgent agent2 = await CreateAgentAsync(new PoolId("bar-default"), properties: props);
			IAgent agent3 = await CreateAgentAsync(new PoolId("bar-myNetworkId"), properties: props);
			IAgent agent4 = await CreateAgentAsync(new PoolId("qux-myComputeId"), properties: props);
			ClusterId clusterId = new("default");

			AllocateResourceParams arp1 = new(clusterId, _user, ComputeProtocol.Latest, new Requirements { Pool = "foo" }) { RequestId = "req1", RequesterIp = ip, ParentLeaseId = null };
			ComputeResource resource1 = await ComputeService.TryAllocateResourceAsync(arp1, CancellationToken.None);
			Assert.AreEqual(agent1.Id, resource1!.AgentId);

			AllocateResourceParams arp2 = new(clusterId, _user, ComputeProtocol.Latest, new Requirements { Pool = "bar-%REQUESTER_NETWORK_ID%" }) { RequestId = "req2", RequesterIp = IPAddress.Parse("15.0.0.1"), ParentLeaseId = null };
			ComputeResource resource2 = await ComputeService.TryAllocateResourceAsync(arp2, CancellationToken.None);
			Assert.AreEqual(agent2.Id, resource2!.AgentId);

			AllocateResourceParams arp3 = new(clusterId, _user, ComputeProtocol.Latest, new Requirements { Pool = "bar-%REQUESTER_NETWORK_ID%" }) { RequestId = "req3", RequesterIp = ip, ParentLeaseId = null };
			ComputeResource resource3 = await ComputeService.TryAllocateResourceAsync(arp3, CancellationToken.None);
			Assert.AreEqual(agent3.Id, resource3!.AgentId);

			AllocateResourceParams arp4 = new(clusterId, _user, ComputeProtocol.Latest, new Requirements { Pool = "qux-%REQUESTER_COMPUTE_ID%" }) { RequestId = "req4", RequesterIp = ip, ParentLeaseId = null };
			ComputeResource resource4 = await ComputeService.TryAllocateResourceAsync(arp4, CancellationToken.None);
			Assert.AreEqual(agent4.Id, resource4!.AgentId);
		}

		[TestMethod]
		public async Task Assignment_RequesterAlsoRunsAgent_IsNotAssignedAsync()
		{
			AllocateResourceParams CreateParams(string ip)
			{
				return new AllocateResourceParams(new ClusterId("default"), _user, ComputeProtocol.Latest, new Requirements { Pool = "foo" }) { RequesterIp = IPAddress.Parse(ip) };
			}

			IAgent agent = await CreateAgentAsync(new PoolId("foo"), properties: ["ComputeIp=11.0.0.1", "ComputePort=5000"]);

			await Assert.ThrowsExactlyAsync<NoComputeResourcesException>(() => ComputeService.TryAllocateResourceAsync(CreateParams("11.0.0.1"), CancellationToken.None));
			await Assert.ThrowsExactlyAsync<NoComputeResourcesException>(() => ComputeService.TryAllocateResourceAsync(CreateParams("11.0.0.1"), CancellationToken.None));

			ComputeResource resource2 = await ComputeService.TryAllocateResourceAsync(CreateParams("11.0.0.2"), CancellationToken.None);
			Assert.AreEqual(agent.Id, resource2!.AgentId);
		}

		[TestMethod]
		public async Task Assignment_PoolInRequirementsAsync()
		{
			AllocateResourceParams CreateParams(string pool)
			{
				return new AllocateResourceParams(new ClusterId("default"), _user, ComputeProtocol.Latest, new Requirements { Pool = pool });
			}

			IAgent agent1 = await CreateAgentAsync(new PoolId("foo"), properties: ["ComputeIp=11.0.0.1", "ComputePort=5000"]);
			IAgent agent2 = await CreateAgentAsync(new PoolId("bar"), properties: ["ComputeIp=11.0.0.2", "ComputePort=5000"]);

			ComputeResource resource1 = await ComputeService.TryAllocateResourceAsync(CreateParams("foo"), CancellationToken.None);
			Assert.AreEqual(agent1.Id, resource1!.AgentId);

			ComputeResource resource2 = await ComputeService.TryAllocateResourceAsync(CreateParams("bar"), CancellationToken.None);
			Assert.AreEqual(agent2.Id, resource2!.AgentId);

			await Assert.ThrowsExactlyAsync<NoComputeResourcesException>(() => ComputeService.TryAllocateResourceAsync(CreateParams("does-not-exist"), CancellationToken.None));
		}
		
		[TestMethod]
		public async Task Assignment_Protocol_Async()
		{
			await CreateComputeAgentAsync("pool1", protocol: ComputeProtocol.Initial);
			Assert.AreEqual(ComputeProtocol.Initial, (await AllocateAsync("pool1"))!.Protocol);
			
			await CreateComputeAgentAsync("pool2", protocol: ComputeProtocol.Latest);
			Assert.AreEqual(ComputeProtocol.Latest, (await AllocateAsync("pool2"))!.Protocol);
			
			await CreateComputeAgentAsync("pool3", protocol: ComputeProtocol.Latest);
			Assert.AreEqual(ComputeProtocol.Initial, (await AllocateAsync("pool3", protocol: ComputeProtocol.Initial))!.Protocol);
		}
		
		[TestMethod]
		public async Task Assignment_NoResources_Async()
		{
			AllocateResourceParams CreateParams(string pool)
			{
				return new AllocateResourceParams(new ClusterId("default"), _user, ComputeProtocol.Latest, new Requirements { Pool = pool, Exclusive = true });
			}
			
			await CreateAgentAsync(new PoolId("foo"), properties: ["ComputeIp=11.0.0.1", "ComputePort=5000"]);
			await ComputeService.TryAllocateResourceAsync(CreateParams("foo"), CancellationToken.None);
			NoComputeResourcesException ex1 = await Assert.ThrowsExactlyAsync<NoComputeResourcesException>(() => ComputeService.TryAllocateResourceAsync(CreateParams("foo"), CancellationToken.None));
			Assert.AreEqual(NoComputeResourcesException.AllResourcesInUse, ex1.Message);
			
			NoComputeResourcesException ex2 = await Assert.ThrowsExactlyAsync<NoComputeResourcesException>(() => ComputeService.TryAllocateResourceAsync(CreateParams("bar"), CancellationToken.None));
			Assert.AreEqual(NoComputeResourcesException.NoMatchingResources, ex2.Message);
		}

		[TestMethod]
		public async Task Assignment_ComputeClusterMemberConditionAsync()
		{
			ClusterId cluster1 = new("cluster1");
			ClusterId cluster2 = new("cluster2");
			PoolId poolFoo = new("foo");
			PoolId poolBar = new("bar");

			IOptionsMonitor<ComputeConfig> computeConfig = ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeConfig>>();
			computeConfig.CurrentValue.Clusters = new List<ComputeClusterConfig>
			{
				new() { Id = cluster1, Condition = $"pool == 'fOO'" }, // Test case-insensitivity of pool ID matching
				new() { Id = cluster2, Condition = $"pool == '{poolBar.ToString()}'" }
			};
			GlobalConfig.CurrentValue.PostLoad(new ServerSettings(), Array.Empty<ILoadedPlugin>(), Array.Empty<IDefaultAclModifier>());

			List<string> props = ["ComputeIp=11.0.0.1", "ComputePort=5000"];
			IAgent agent1 = await CreateAgentAsync(new PoolId("foo"), properties: props);
			IAgent agent2 = await CreateAgentAsync(new PoolId("bar"), properties: props);

			{
				AllocateResourceParams arpFoo = new(cluster1, _user, ComputeProtocol.Latest, new Requirements { Pool = poolFoo.ToString() });
				Assert.AreEqual(agent1.Id, (await ComputeService.TryAllocateResourceAsync(arpFoo, CancellationToken.None))!.AgentId);

				AllocateResourceParams arpBar = new(cluster1, _user, ComputeProtocol.Latest, new Requirements { Pool = poolBar.ToString() });
				await Assert.ThrowsExactlyAsync<NoComputeResourcesException>(() => ComputeService.TryAllocateResourceAsync(arpBar, CancellationToken.None));
			}

			{
				AllocateResourceParams arpFoo = new(cluster2, _user, ComputeProtocol.Latest, new Requirements { Pool = poolFoo.ToString() });
				await Assert.ThrowsExactlyAsync<NoComputeResourcesException>(() => ComputeService.TryAllocateResourceAsync(arpFoo, CancellationToken.None));

				AllocateResourceParams arpBar = new(cluster2, _user, ComputeProtocol.Latest, new Requirements { Pool = poolBar.ToString() });
				Assert.AreEqual(agent2.Id, (await ComputeService.TryAllocateResourceAsync(arpBar, CancellationToken.None))!.AgentId);
			}
		}

		#region Cluster
		[TestMethod]
		[DataRow("11.0.0.1", "11.0.0.1", null, false)]
		[DataRow("11.0.0.1", "11.0.0.1", "200.20.20.20", false)]
		[DataRow("200.20.20.20", "11.0.0.1", "200.20.20.20", true)]
		[DataRow("11.0.0.1", "11.0.0.1", "bad-ip", true)]
		[DataRow("200.20.20.20", null, "200.20.20.20", true)]
		public void Cluster_ResolveRequesterIp(string expectIp, string? internalIp, string? publicIp, bool? usePublicIp)
		{
			Assert.AreEqual(IPAddress.Parse(expectIp), ComputeService.ResolveRequesterIp(internalIp == null ? null : IPAddress.Parse(internalIp), usePublicIp, publicIp));
		}

		[TestMethod]
		public void Cluster_FindBest()
		{
			ComputeConfig computeConfig = new()
			{
				Networks = [
				new NetworkConfig { CidrBlock = "11.0.0.0/16", Id = "network1", ComputeId = "compute1" },
				new NetworkConfig { CidrBlock = "12.0.0.0/16", Id = "network2", ComputeId = "compute2" },
			]
			};

			PluginConfigOptions configOptions = new PluginConfigOptions(ConfigVersion.Latest, Enumerable.Empty<IPluginConfig>(), new HordeServer.Acls.AclConfig());
			computeConfig.PostLoad(configOptions);

			Assert.AreEqual(new ClusterId("compute1"), ComputeService.FindBestComputeClusterId(computeConfig, IPAddress.Parse("11.0.0.1")));
			Assert.AreEqual(new ClusterId("compute2"), ComputeService.FindBestComputeClusterId(computeConfig, IPAddress.Parse("12.0.1.1")));
			Assert.ThrowsExactly<ComputeServiceException>(() => ComputeService.FindBestComputeClusterId(computeConfig, IPAddress.Parse("123.123.123.123")));

			ComputeConfig globalConfigCatchAll = new()
			{
				Networks = [new NetworkConfig { CidrBlock = "0.0.0.0/0", Id = "catchAll", ComputeId = "catchAll" }]
			};
			globalConfigCatchAll.PostLoad(configOptions);
			Assert.AreEqual(new ClusterId("catchAll"), ComputeService.FindBestComputeClusterId(globalConfigCatchAll, IPAddress.Parse("123.123.123.123")));
		}
		#endregion Cluster
		
		#region Connection
		[TestMethod]
		public async Task Connection_Direct_IpConnection_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(ConnectionMode.Direct);
			Assert.AreEqual(ConnectionMode.Direct, cr!.ConnectionMode);
			Assert.AreEqual("11.0.0.1", cr.Ip.ToString());
			Assert.IsNull(cr.ConnectionAddress);
		}

		[TestMethod]
		public async Task Connection_Direct_PortsAreMapped_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(ConnectionMode.Direct, ports: new Dictionary<string, int> { { "myOtherPort", 13000 }, { "myPort", 12000 } });
			Assert.AreEqual(3, cr!.Ports.Count);
			Assert.AreEqual(new ComputeResourcePort(5000, 5000), cr.Ports[ConnectionMetadataPort.ComputeId]);
			Assert.AreEqual(new ComputeResourcePort(12000, 12000), cr.Ports["myPort"]);
			Assert.AreEqual(new ComputeResourcePort(13000, 13000), cr.Ports["myOtherPort"]);
		}

		[TestMethod]
		public async Task Connection_Tunnel_IpConnection_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(ConnectionMode.Tunnel, tunnelAddress: "localhost:3344");
			Assert.AreEqual(ConnectionMode.Tunnel, cr!.ConnectionMode);
			Assert.AreEqual("11.0.0.1", cr.Ip.ToString());
			Assert.AreEqual("localhost:3344", cr.ConnectionAddress);
		}

		[TestMethod]
		public async Task Connection_Tunnel_PortsAreMapped_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(ConnectionMode.Tunnel, tunnelAddress: "localhost:3344", ports: new Dictionary<string, int> { { "myOtherPort", 13000 }, { "myPort", 12000 } });
			Assert.AreEqual(3, cr!.Ports.Count);
			Assert.AreEqual(new ComputeResourcePort(-1, 5000), cr.Ports[ConnectionMetadataPort.ComputeId]);
			Assert.AreEqual(new ComputeResourcePort(-1, 12000), cr.Ports["myPort"]);
			Assert.AreEqual(new ComputeResourcePort(-1, 13000), cr.Ports["myOtherPort"]);
		}

		[TestMethod]
		public async Task Connection_Relay_IpConnection_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(ConnectionMode.Relay);
			Assert.AreEqual(ConnectionMode.Relay, cr!.ConnectionMode);
			Assert.AreEqual("11.0.0.1", cr.Ip.ToString());
			Assert.AreEqual("192.168.1.1", cr.ConnectionAddress);
		}

		[TestMethod]
		public async Task Connection_Relay_PortsAreMapped_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(ConnectionMode.Relay, ports: new Dictionary<string, int> { { "myOtherPort", 13000 }, { "myPort", 12000 } });
			Assert.AreEqual(ConnectionMode.Relay, cr!.ConnectionMode);
			Assert.AreEqual(3, cr.Ports.Count);
			Assert.AreEqual(new ComputeResourcePort(12214, 5000), cr.Ports[ConnectionMetadataPort.ComputeId]);
			Assert.AreEqual(new ComputeResourcePort(18656, 12000), cr.Ports["myPort"]);
			Assert.AreEqual(new ComputeResourcePort(23151, 13000), cr.Ports["myOtherPort"]);
		}

		[TestMethod]
		public async Task Connection_Relay_PortMappingFailure_Async()
		{
			// The relay ports picked are taken by another server on every attempt
			int numAttempts = 0;
			AgentRelayService.SetTestBeforeReservePorts(ports =>
			{
				numAttempts++;
				return TakeRelayPortsAsync(ports);
			});

			await CreateAgentAsync(new PoolId("myPool"), properties: ["ComputeIp=11.0.0.2", "ComputePort=5000"]);
			NoComputeResourcesException ex = await Assert.ThrowsExactlyAsync<NoComputeResourcesException>(() => AllocateWithAgentAsync(ConnectionMode.Relay));

			// Relay ports belong to the cluster, so the second agent is not tried: the client gets a 503 with the reason
			Assert.AreEqual($"Unable to find an available port range in cluster {_cluster1} after 10 attempts", ex.Message);
			Assert.AreEqual(10, numAttempts); // Default for AgentRelayService.AddPortMappingAsync
			Assert.AreEqual(0, (await AgentRelayService.GetPortMappingsAsync(_cluster1)).portMappings.Count);
		}
		
		[TestMethod]
		public async Task Connection_UbaCache_CacheServerDefined_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(useUbaCache: true, ubaConfig: _uccc, acl: _ubaCacheReadAcl);
			Assert.AreEqual("1.2.3.4:3333", cr!.Uba!.CacheEndpoint);
			Assert.IsTrue(Regex.IsMatch(cr.Uba!.CacheSessionKey, "^[0-9a-fA-F]{32}$"));
		}
		
		[TestMethod]
		public async Task Connection_UbaCache_ReadPermission_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(useUbaCache: true, ubaConfig: _uccc, acl: _ubaCacheReadAcl);
			Assert.IsFalse(cr!.Uba!.WriteAccess);
		}
		
		[TestMethod]
		public async Task Connection_UbaCache_WritePermission_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(useUbaCache: true, ubaConfig: _uccc, acl: _ubaCacheWriteAcl);
			Assert.IsTrue(cr!.Uba!.WriteAccess);
		}
		
		[TestMethod]
		public async Task Connection_UbaCache_ReadWritePermission_Async()
		{
			ComputeResource? cr = await AllocateWithAgentAsync(useUbaCache: true, ubaConfig: _uccc, acl: _ubaCacheReadWriteAcl);
			Assert.IsTrue(cr!.Uba!.WriteAccess);
		}
		
		[TestMethod]
		[Ignore] // Uncomment to manually test allocation with a local UBA cache server
		public async Task Connection_UbaCache_RealServer_Async()
		{
			UbaComputeClusterConfig uccc = new()
			{
				CacheEndpoint = "localhost:7009",
				CacheHttpEndpoint = "localhost:7010",
				CacheHttpCrypto = "6C4AD3E4406C08C9C435DE3B4F400FD4"
			};
			using HttpClient httpClient = new ();
			ComputeResource? cr = await AllocateWithAgentAsync(useUbaCache: true, ubaConfig: uccc, httpClient: httpClient, acl: _ubaCacheReadAcl);
			Assert.AreEqual(uccc.CacheEndpoint, cr!.Uba!.CacheEndpoint);
			Console.WriteLine("CacheSessionKey: " + cr.Uba!.CacheSessionKey);
			Assert.IsTrue(Regex.IsMatch(cr.Uba!.CacheSessionKey, "^[0-9a-fA-F]{32}$"));
		}
		
		[TestMethod]
		public async Task Connection_UbaCache_CacheServerNotDefined_Async()
		{
			// A cluster without a cache still hands out compute, just without UBA cache settings
			ComputeResource? cr1 = await AllocateWithAgentAsync(useUbaCache: true, ubaConfig: null);
			Assert.IsNotNull(cr1);
			Assert.IsNull(cr1.Uba);
		}
		
		[TestMethod]
		public void UbaCacheConfiguredDetection()
		{
			Assert.IsFalse(ComputeService.IsUbaCacheConfigured(new ComputeClusterConfig()));
			Assert.IsFalse(ComputeService.IsUbaCacheConfigured(new ComputeClusterConfig { Uba = new UbaComputeClusterConfig { CacheEndpoint = "localhost:7009", CacheHttpEndpoint = null, CacheHttpCrypto = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" } }));
			Assert.IsFalse(ComputeService.IsUbaCacheConfigured(new ComputeClusterConfig { Uba = new UbaComputeClusterConfig { CacheEndpoint = "", CacheHttpEndpoint = "localhost:7010", CacheHttpCrypto = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" } }));
			Assert.IsTrue(ComputeService.IsUbaCacheConfigured(new ComputeClusterConfig { Uba = new UbaComputeClusterConfig { CacheEndpoint = "localhost:7009", CacheHttpEndpoint = "localhost:7010", CacheHttpCrypto = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" } }));
		}
		
		#endregion Connection
		
		[SuppressMessage("Reliability", "CA2000:Dispose objects before losing scope", Justification = "Ignore to simplify test")]
		private async Task<ComputeService> CreateComputeServiceWithAgentAsync(string? tunnelAddress, string pool, ComputeClusterConfig ccc, HttpClient? httpClient = null)
		{
			StubMessageHandler ubaCacheOk = new(HttpStatusCode.OK, "");
			IOptionsMonitor<ComputeConfig> computeConfig = ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeConfig>>();
			ComputeServerConfig ss = new() { ComputeTunnelAddress = tunnelAddress };
			ComputeService cs = new(AgentCollection, ServiceProvider.GetRequiredService<IAgentScheduler>(), LogCollection, AgentService, AgentRelayService, GetRedisServiceSingleton(),
				httpClient ?? new HttpClient(ubaCacheOk), new TestOptionsMonitor<ComputeServerConfig>(ss), computeConfig, Clock, Tracer, Meter,
				NullLogger<ComputeService>.Instance);
			await CreateAgentAsync(new PoolId(pool), properties: ["ComputeIp=11.0.0.1", "ComputePort=5000"]);
			computeConfig.CurrentValue.Clusters = [ccc];
			computeConfig.CurrentValue.PostLoad(new PluginConfigOptions(ConfigVersion.Latest, Enumerable.Empty<IPluginConfig>(), new AclConfig()));
			AgentRelayService.SetRandomSeed(1);
			return cs;
		}

		private async Task<ComputeResource?> AllocateWithAgentAsync(
			ConnectionMode connectionMode = ConnectionMode.Direct,
			Dictionary<string, int>? ports = null,
			bool usePublicIp = false,
			string[]? relayIps = null,
			string? tunnelAddress = null,
			bool useUbaCache = false,
			UbaComputeClusterConfig? ubaConfig = null,
			ComputeProtocol protocol = ComputeProtocol.Latest,
			string pool = "myPool",
			HttpClient? httpClient = null,
			AclConfig? acl = null)
		{
			ComputeClusterConfig ccc = new() { Id = _cluster1, Uba = ubaConfig };
			if (acl != null)
			{
				ccc.Acl = acl;
			}
			await using ComputeService cs = await CreateComputeServiceWithAgentAsync(tunnelAddress, pool, ccc, httpClient);
			
			AllocateResourceParams arp = new(_cluster1, _user, protocol, new Requirements() { Pool = pool })
			{
				ConnectionMode = connectionMode,
				Ports = ports ?? new Dictionary<string, int>(),
				UsePublicIp = usePublicIp,
				UseUbaCache = useUbaCache
			};
			IPAddress[] defaultRelayIps = { IPAddress.Parse("192.168.1.1") };
			await AgentRelayService.UpdateAgentHeartbeatAsync(_cluster1, "myrelay", relayIps?.Select(IPAddress.Parse) ?? defaultRelayIps);
			return await cs.TryAllocateResourceAsync(arp, CancellationToken.None);
		}
		
		private async Task<ComputeResource?> AllocateAsync(
			string pool = "defaultTestPool",
			ConnectionMode connectionMode = ConnectionMode.Direct,
			Dictionary<string, int>? ports = null,
			bool usePublicIp = false,
			ComputeProtocol protocol = ComputeProtocol.Latest)
		{
			AllocateResourceParams arp = new(new ClusterId("default"), _user, protocol, new Requirements() { Pool = pool })
			{
				ConnectionMode = connectionMode,
				Ports = ports ?? new Dictionary<string, int>(),
				UsePublicIp = usePublicIp
			};
			return await ComputeService.TryAllocateResourceAsync(arp, CancellationToken.None);
		}
		
		private Task<IAgent> CreateComputeAgentAsync(
			string poolId = "defaultTestPool",
			string ip = "10.0.0.1",
			int port = 5000,
			ComputeProtocol protocol = ComputeProtocol.Latest)
		{
			List<string> props = [$"{KnownPropertyNames.ComputeIp}={ip}", $"{KnownPropertyNames.ComputePort}={port}", $"{KnownPropertyNames.ComputeProtocol}={(int)protocol}"];
			return CreateAgentAsync(new PoolId(poolId), properties: props);
		}

		private Task TakeRelayPortsAsync(IReadOnlySet<int> ports)
		{
			// Simulates another server reserving the same relay ports just before this one does
			return GetRedisServiceSingleton().GetDatabase().SetAddAsync($"relay/used-ports/{_cluster1}", ports.Select(x => (RedisValue)x).ToArray());
		}

		private static void AssertContainsMeasurement(List<Measurement<int>> actualMeasurements, int expectedValue, string expectedResource, string expectedClusterId, string expectedPool)
		{
			Dictionary<string, string> expectedTags = new()
			{
				{ "resource", expectedResource },
				{ "cluster", expectedClusterId },
				{ "pool", expectedPool }
			};

			foreach (Measurement<int> measurement in actualMeasurements)
			{
				Dictionary<string, string> actualTags = measurement.Tags.ToArray().ToDictionary(
					kvp => kvp.Key,
					kvp => (string)kvp.Value!);

				bool areTagsEqual = actualTags.Count == expectedTags.Count &&
									actualTags.OrderBy(kvp => kvp.Key)
										.SequenceEqual(expectedTags.OrderBy(kvp => kvp.Key));

				if (areTagsEqual && expectedValue == measurement.Value)
				{
					return;
				}
			}

			Console.WriteLine("Actual:");
			foreach (Measurement<int> m in actualMeasurements)
			{
				Console.WriteLine($"Measurement(value={m.Value} tags={String.Join(',', m.Tags.ToArray())}");
			}
			Assert.Fail("Unable to find measurement");
		}
	}
}