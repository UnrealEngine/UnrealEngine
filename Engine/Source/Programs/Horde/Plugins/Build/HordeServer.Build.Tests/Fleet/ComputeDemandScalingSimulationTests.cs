// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Horde.Compute;
using HordeServer.Acls;
using HordeServer.Agents.Fleet;
using HordeServer.Agents.Pools;
using HordeServer.Compute;
using HordeServer.Plugins;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;

namespace HordeServer.Tests.Fleet
{
	/// <summary>
	/// Simulates UBA sessions reporting demand every 5 s, the fleet publishing it every tick (30 s today), and an auto scaling group target-tracking it.
	/// Shows that decay keeps the pool from scaling in and back out while builds run, and measures responsiveness against cost.
	/// </summary>
	[TestClass]
	public class ComputeDemandScalingSimulationTests : BuildTestSetup
	{
		const int CoresPerInstance = 16;
		static readonly TimeSpan s_reportInterval = TimeSpan.FromSeconds(5);
		static readonly TimeSpan s_bootDelay = TimeSpan.FromSeconds(45);
		static readonly ClusterId s_cluster = new("default");

		/// <summary>
		/// One report from a client: cores needed and optionally remaining work. Null sends nothing.
		/// </summary>
		record Report(int Needed, int? Remaining = null, int? Active = null);

		record Settings(int HalfLifeSeconds = 60, double TargetUtilization = 0.85, int? MaxDemandPerSession = 576, int TickSeconds = 30);

		/// <summary>
		/// Stand-in for an EC2 auto scaling group with a target tracking policy on ComputeDemandCores.
		/// Acts on the metric one fleet tick late, boots instances in <see cref="s_bootDelay"/> and scales in immediately,
		/// which is harsher than AWS so that flapping shows up.
		/// </summary>
		sealed class SimulatedAutoScalingGroup(double targetUtilization)
		{
			readonly List<DateTime> _bootingReadyAt = new();
			DateTime? _lastScaleIn;
			public int InService { get; private set; }
			public int Booting => _bootingReadyAt.Count;
			public int Total => InService + Booting;
			public int ScaleIns { get; private set; }
			public int ScaleOuts { get; private set; }
			public int Flaps { get; private set; }

			public void Decide(DateTime utcNow, double demandCores)
			{
				int desired = (int)Math.Ceiling(demandCores / (targetUtilization * CoresPerInstance));
				if (desired > Total)
				{
					ScaleOuts++;
					Flaps += (_lastScaleIn != null && utcNow - _lastScaleIn < TimeSpan.FromMinutes(2)) ? 1 : 0;
					for (int i = Total; i < desired; i++)
					{
						_bootingReadyAt.Add(utcNow + s_bootDelay);
					}
				}
				else if (desired < Total)
				{
					ScaleIns++;
					_lastScaleIn = utcNow;
					int remove = Total - desired;
					int fromBooting = Math.Min(remove, Booting);
					_bootingReadyAt.RemoveRange(Booting - fromBooting, fromBooting);
					InService -= remove - fromBooting;
				}
			}

			public void Advance(DateTime utcNow)
			{
				InService += _bootingReadyAt.RemoveAll(x => x <= utcNow);
			}
		}

		record Sample(TimeSpan Time, int Needed, int Published, int Total, int InService);

		sealed record Result(string Name, Settings Settings, SimulatedAutoScalingGroup Group, List<Sample> Samples, double UnmetCoreSeconds, double PaidCoreSeconds, double IdleCoreSeconds)
		{
			public string Summary
				=> $"{Name,-34} tick {Settings.TickSeconds,2}s halfLife {Settings.HalfLifeSeconds,3}s util {Settings.TargetUtilization:0.00} | unmet {UnmetCoreSeconds / 3600,7:0.0} core-h | paid {PaidCoreSeconds / 3600,7:0.0} core-h | idle {IdleCoreSeconds / 3600,6:0.0} core-h | out {Group.ScaleOuts,2} in {Group.ScaleIns,2} flaps {Group.Flaps,2}";

			public bool NeverDropsBefore(double seconds)
			{
				List<Sample> during = Samples.Where(x => x.Time.TotalSeconds < seconds).ToList();
				return during.Zip(during.Skip(1)).All(x => x.Second.Total >= x.First.Total);
			}

			public bool NeverRisesAfter(double seconds)
			{
				List<Sample> after = Samples.Where(x => x.Time.TotalSeconds >= seconds).ToList();
				return after.Zip(after.Skip(1)).All(x => x.Second.Total <= x.First.Total);
			}
		}

		void ConfigureCluster(Settings settings)
		{
			ComputeConfig computeConfig = ServiceProvider.GetRequiredService<IOptionsMonitor<ComputeConfig>>().CurrentValue;
			computeConfig.Clusters = [new ComputeClusterConfig { Id = s_cluster, DemandDecayHalfLifeSeconds = settings.HalfLifeSeconds, MaxDemandPerSession = settings.MaxDemandPerSession }];
			computeConfig.PostLoad(new PluginConfigOptions(ConfigVersion.Latest, Enumerable.Empty<IPluginConfig>(), new AclConfig()));
		}

		int _runIndex;

		async Task<Result> RunAsync(string name, Settings settings, TimeSpan duration, IReadOnlyList<Func<TimeSpan, Report?>> clients, bool printTimeline = true)
		{
			ConfigureCluster(settings);
			string poolName = $"uba-pool-{_runIndex++}";
			IPool pool = await CreatePoolAsync(new() { Name = poolName, EnableAutoscaling = true, MinAgents = 0, NumReserveAgents = 0 });
			FakeAmazonCloudWatch cloudWatch = new();
			ComputeDemandAwsMetricStrategy strategy = new(ComputeService, cloudWatch.Get(), new ComputeDemandAwsMetricSettings { TargetUtilization = settings.TargetUtilization }, Clock, NullLogger.Instance);

			SimulatedAutoScalingGroup group = new(settings.TargetUtilization);
			List<Sample> samples = new();
			double? lastPublished = null;
			double unmet = 0, paid = 0, idle = 0;

			if (printTimeline)
			{
				Console.WriteLine($"== {name} (half-life {settings.HalfLifeSeconds}s, utilization {settings.TargetUtilization}, session cap {settings.MaxDemandPerSession?.ToString() ?? "off"})");
				Console.WriteLine("   time  needed  published  instances (in service)");
			}
			for (TimeSpan time = TimeSpan.Zero; time <= duration; time += s_reportInterval)
			{
				int needed = 0;
				for (int idx = 0; idx < clients.Count; idx++)
				{
					Report? report = clients[idx](time);
					if (report != null)
					{
						Dictionary<string, int> resourceNeeds = new() { ["LogicalCores"] = report.Needed };
						if (report.Remaining != null)
						{
							resourceNeeds["LogicalCoresRemaining"] = report.Remaining.Value;
						}
						if (report.Active != null)
						{
							resourceNeeds["LogicalCoresActive"] = report.Active.Value;
						}
						await ComputeService.SetResourceNeedsAsync(s_cluster, $"session{idx}", poolName, resourceNeeds);
						needed += report.Needed;
					}
				}

				if (time.TotalSeconds % settings.TickSeconds == 0)
				{
					if (lastPublished != null)
					{
						group.Decide(Clock.UtcNow, lastPublished.Value);
					}
					await strategy.CalculatePoolSizeAsync(pool, []);
					lastPublished = cloudWatch.GetMetricData("Horde").Last(x => x.MetricName == "ComputeDemandCores").Value;

					samples.Add(new Sample(time, needed, (int)lastPublished.Value, group.Total, group.InService));
					if (printTimeline)
					{
						Console.WriteLine($"  {time.TotalSeconds,5:0}s {needed,7} {lastPublished,10} {group.Total,10} ({group.InService})");
					}
				}

				int inServiceCores = group.InService * CoresPerInstance;
				unmet += Math.Max(0, needed - inServiceCores) * s_reportInterval.TotalSeconds;
				paid += group.Total * CoresPerInstance * s_reportInterval.TotalSeconds;
				idle += Math.Max(0, group.Total * CoresPerInstance - needed) * s_reportInterval.TotalSeconds;

				group.Advance(Clock.UtcNow);
				await Clock.AdvanceAsync(s_reportInterval);
			}

			Result result = new(name, settings, group, samples, unmet, paid, idle);
			Console.WriteLine("   " + result.Summary);
			return result;
		}

		static int InstancesFor(int cores, double targetUtilization = 0.85) => (int)Math.Ceiling(cores / (targetUtilization * CoresPerInstance));

		static bool InStageBoundary(double t, params double[] starts) => starts.Any(x => t >= x && t < x + 10);

		/// <summary>
		/// Starts at 10 cores, grows to 100 with stage boundaries where ready work briefly drops to nothing, then finishes with nothing left
		/// </summary>
		static Report? GrowingBuild(TimeSpan time)
		{
			double t = time.TotalSeconds;
			if (t >= 420)
			{
				return new Report(0, Remaining: 0);
			}
			int needed = t < 60 ? 10 : (int)Math.Min(100, 10 + (t - 60) * 90 / 120);
			return new Report(InStageBoundary(t, 90, 150, 270) ? 0 : needed, Remaining: 400);
		}

		/// <summary>
		/// Starts at 10 cores with 3000 cores of work remaining, ramps up to all 3000 with stage boundaries, holds,
		/// then drains as the remaining work runs out, and finishes with nothing left
		/// </summary>
		static Report? RampTo3000(TimeSpan time)
		{
			double t = time.TotalSeconds;
			if (t >= 900)
			{
				return new Report(0, Remaining: 0);
			}
			if (t < 120)
			{
				return new Report(10, Remaining: 3000);
			}
			if (t < 600)
			{
				int needed = (int)Math.Min(3000, 10 + (t - 120) * 2990 / 300);
				return new Report(InStageBoundary(t, 200, 300, 380, 500) ? 0 : needed, Remaining: 3000);
			}
			int remaining = (int)Math.Max(0, 3000 - (t - 600) * 10);
			return new Report(remaining, Remaining: remaining);
		}

		/// <summary>
		/// A long serial step: 10 cores needed for four minutes with 3000 cores of work queued behind it, then 3000 ready at once
		/// </summary>
		static Report? SerialStepThen3000(TimeSpan time)
		{
			double t = time.TotalSeconds;
			return t < 240 ? new Report(10, Remaining: 3000) : t < 480 ? new Report(3000, Remaining: 3000) : new Report(0, Remaining: 0);
		}

		/// <summary>
		/// Twelve 100-core builds from clients that do not report remaining work, starting 40 s apart. Each sends UnrealBuildTool's
		/// end-of-session report (nothing needed, nothing held) once when done, then nothing.
		/// </summary>
		static List<Func<TimeSpan, Report?>> BurstyOldClients()
			=> Enumerable.Range(0, 12).Select<int, Func<TimeSpan, Report?>>(idx => time =>
			{
				double t = time.TotalSeconds - idx * 40;
				return t < 0 ? null : t < 90 ? new Report(100) : t < 95 ? new Report(0, Active: 0) : null;
			}).ToList();

		[TestMethod]
		public async Task GrowingDemandScalesOutWithoutScalingInAsync()
		{
			Result result = await RunAsync("10 -> 100 cores", new Settings(), TimeSpan.FromSeconds(540), [GrowingBuild]);

			Assert.IsTrue(result.NeverDropsBefore(420), "Instances never drop during the build");
			Assert.AreEqual(InstancesFor(100), result.Samples.Last(x => x.Time.TotalSeconds < 420).InService);
			Assert.AreEqual(0, result.Group.Flaps);
			Assert.AreEqual(1, result.Group.ScaleIns, "Only scales in once the build is done");

			// The build said nothing was left, so the pool empties at the next decisions instead of decaying for minutes
			Assert.AreEqual(0, result.Samples.First(x => x.Time.TotalSeconds >= 450).Published);
			Assert.AreEqual(0, result.Samples.Last().Total);
		}

		[TestMethod]
		public async Task GrowingDemandWithoutDecayScalesInAndBackOutAsync()
		{
			Result result = await RunAsync("10 -> 100 cores", new Settings(HalfLifeSeconds: 0), TimeSpan.FromSeconds(540), [GrowingBuild]);
			Assert.IsTrue(result.Group.Flaps > 0, "Without decay, stage boundaries scale the pool in and back out");
		}

		[TestMethod]
		public async Task RampTo3000WithoutCapsAsync()
		{
			Result result = await RunAsync("10 -> 3000 cores, caps off", new Settings(MaxDemandPerSession: null), TimeSpan.FromSeconds(1020), [RampTo3000]);

			Assert.AreEqual(1, result.Samples.First(x => x.Time.TotalSeconds == 90).Total, "3000 cores remaining does not pre-scale while 10 are needed");
			Assert.IsTrue(result.NeverDropsBefore(600), "Instances never drop while ramping or at stage boundaries");
			Assert.AreEqual(InstancesFor(3000), result.Samples.First(x => x.Time.TotalSeconds == 570).InService, "Reaches full capacity");
			Assert.IsTrue(result.NeverRisesAfter(600), "Shrinks with the remaining work, never back out");
			Assert.AreEqual(0, result.Group.Flaps);
			Assert.AreEqual(0, result.Samples.Last().Total);
		}

		[TestMethod]
		public async Task RampTo3000WithDefaultSessionCapAsync()
		{
			Result result = await RunAsync("10 -> 3000 cores, 576 cap", new Settings(), TimeSpan.FromSeconds(1020), [RampTo3000]);

			Assert.AreEqual(576, result.Samples.Max(x => x.Published), "One session's demand counts for at most 576 cores");
			Assert.AreEqual(InstancesFor(576), result.Samples.Max(x => x.Total));
			Assert.AreEqual(0, result.Group.Flaps);
		}

		[TestMethod]
		public async Task SerialStepDoesNotPreScaleAsync()
		{
			Result result = await RunAsync("serial step, then 3000 cores", new Settings(MaxDemandPerSession: null), TimeSpan.FromSeconds(600), [SerialStepThen3000]);

			Assert.IsTrue(result.Samples.Where(x => x.Time.TotalSeconds < 240).All(x => x.Total <= 1), "Remaining work alone never scales out");
			Assert.AreEqual(InstancesFor(3000), result.Samples.First(x => x.Time.TotalSeconds == 330).InService, "Full capacity within one decision plus boot");
		}

		[TestMethod]
		public async Task FinishedSessionsDoNotDecayAsync()
		{
			// A finished session's helpers serve the next session, so decaying its demand would count those cores twice
			Result withDecay = await RunAsync("12 bursty 100-core builds", new Settings(), TimeSpan.FromSeconds(720), BurstyOldClients());
			Result withoutDecay = await RunAsync("12 bursty 100-core builds", new Settings(HalfLifeSeconds: 0), TimeSpan.FromSeconds(720), BurstyOldClients());

			Assert.AreEqual(withoutDecay.PaidCoreSeconds, withDecay.PaidCoreSeconds, "Decay costs nothing extra when sessions churn");
			Assert.AreEqual(withoutDecay.Group.Flaps, withDecay.Group.Flaps, "Decay adds no flapping when sessions churn");
			Assert.IsTrue(withDecay.Samples.Max(x => x.Published) <= withDecay.Samples.Max(x => x.Needed), "Published demand never exceeds what sessions need");
			Assert.IsTrue(withDecay.NeverRisesAfter(540), "Shrinks once the last build is done");
		}

		[TestMethod]
		public async Task TwoClientsDemandIsSummedAsync()
		{
			Result result = await RunAsync("two clients, 40 + 60 cores", new Settings(), TimeSpan.FromSeconds(300), [_ => new Report(40), _ => new Report(60)]);

			Sample last = result.Samples.Last();
			Assert.AreEqual(100, last.Needed);
			Assert.AreEqual(100, last.Published);
			Assert.AreEqual(InstancesFor(100), last.InService);
			Assert.AreEqual(0, result.Group.ScaleIns);
		}

		[TestMethod]
		public async Task DemandDecaysAfterBuildWithoutRemainingWorkAsync()
		{
			// A client that does not report remaining work: sends zero once when done, then nothing
			static Report? Build(TimeSpan time) => time.TotalSeconds < 180 ? new Report(100) : time.TotalSeconds < 185 ? new Report(0) : null;
			Result result = await RunAsync("100 cores, done without remaining", new Settings(), TimeSpan.FromSeconds(420), [Build]);

			List<Sample> afterBuild = result.Samples.Where(x => x.Time.TotalSeconds >= 180).ToList();
			Assert.IsTrue(afterBuild.First().Published > 0, "Demand decays instead of dropping");
			Assert.IsTrue(afterBuild.Zip(afterBuild.Skip(1)).All(x => x.Second.Published <= x.First.Published), "Decaying demand never rises");
			Assert.IsTrue(result.NeverRisesAfter(180), "The pool never scales back out");
			Assert.AreEqual(0, result.Samples.Last().Total, "Empties once the finished session expires");
		}

		/// <summary>
		/// Not a pass/fail test: prints responsiveness against cost for each scenario across decay half-lives and target utilizations
		/// </summary>
		[TestMethod]
		[Ignore("Prints a sweep of settings for tuning; has no assertions, so run it by removing this attribute locally")]
		public async Task SettingsSweepAsync()
		{
			(string Name, TimeSpan Duration, Func<List<Func<TimeSpan, Report?>>> Clients)[] scenarios =
			[
				("10 -> 100 cores", TimeSpan.FromSeconds(540), () => [GrowingBuild]),
				("10 -> 3000 cores", TimeSpan.FromSeconds(1020), () => [RampTo3000]),
				("serial step, then 3000", TimeSpan.FromSeconds(600), () => [SerialStepThen3000]),
				("12 bursty builds, no remaining", TimeSpan.FromSeconds(720), BurstyOldClients),
			];

			Console.WriteLine("== Settings sweep (caps off)");
			foreach ((string name, TimeSpan duration, Func<List<Func<TimeSpan, Report?>>> clients) in scenarios)
			{
				foreach (int tick in new[] { 30, 10 })
				{
					foreach (int halfLife in new[] { 0, 60 })
					{
						foreach (double utilization in new[] { 0.7, 0.85, 0.95 })
						{
							await RunAsync(name, new Settings(halfLife, utilization, MaxDemandPerSession: null, TickSeconds: tick), duration, clients(), printTimeline: false);
						}
					}
				}
			}
		}
	}
}
