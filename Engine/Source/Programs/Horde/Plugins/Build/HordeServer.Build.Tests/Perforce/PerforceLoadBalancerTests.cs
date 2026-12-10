// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Net;
using HordeServer.VersionControl.Perforce;
using HordeServer.Server;
using Microsoft.Extensions.Diagnostics.HealthChecks;
using Microsoft.Extensions.Logging;
using StackExchange.Redis;

namespace HordeServer.Tests.Perforce;

/// <summary>
/// Fake implementation of IHealthMonitor for tests
/// </summary>
/// <typeparam name="T"></typeparam>
public class FakeHealthMonitor<T> : IHealthMonitor<T>
{
	/// <summary>Name set by SetName()</summary>
	public string Name { get; set; } = "<not-set>";

	/// <summary>Updates sent</summary>
	public List<(HealthStatus result, string? message, DateTimeOffset? timestamp)> Updates { get; } = [];

	/// <inheritdoc/>
	public void SetName(string name) { Name = name; }

	/// <inheritdoc/>
	public Task UpdateAsync(HealthStatus result, string? message = null, DateTimeOffset? timestamp = null)
	{
		Updates.Add((result, message, timestamp));
		return Task.CompletedTask;
	}
}

internal class HttpMessageHandlerStub(HttpStatusCode statusCode, string content) : HttpMessageHandler
{
	public string Content { get; set; } = content;
	protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
	{
		return Task.FromResult(new HttpResponseMessage(statusCode) { Content = new StringContent(Content) });
	}
}

[TestClass]
public class PerforceLoadBalancerTests : BuildTestSetup
{
	private const string PerforceHostname = "";

	private readonly ILogger<PerforceLoadBalancer> _logger = CreateConsoleLogger<PerforceLoadBalancer>();
	private readonly FakeHealthMonitor<PerforceLoadBalancer> _healthMonitor = new();

	[TestMethod]
	public async Task StatusHealthyViaInfoAsync()
	{
		CheckPerforceServerIsSet();
		GlobalConfig gc = GetConfig([PerforceHostname]);
		PerforceLoadBalancer plb = Create(gc, "");
		await plb.UpdateHealthTestOnlyAsync("myCluster", PerforceHostname, null, CancellationToken.None);
		IPerforceServer server = (await plb.GetServersAsync(CancellationToken.None)).First();
		Assert.AreEqual(PerforceServerStatus.Healthy, server.Status);
	}

	[TestMethod]
	public async Task StatusHealthyViaHttpAsync()
	{
		const string Server = "server1:1666";
		GlobalConfig gc = GetConfig([Server]);
		PerforceLoadBalancer plb = Create(gc, GetHealthCheckJsonForStatus(PerforceServerStatus.Healthy));
		plb._p4InfoProbeOverride = CreateProbeStub(PerforceServerStatus.Healthy);
		await plb.UpdateHealthTestOnlyAsync("myCluster", Server, "http://stub-handler-is-used", CancellationToken.None);
		IPerforceServer server = (await plb.GetServersAsync(CancellationToken.None)).First();
		Assert.AreEqual(PerforceServerStatus.Healthy, server.Status);
	}

	[TestMethod]
	public async Task StatusUnhealthyViaHttpAsync()
	{
		const string Server = "server1:1666";
		GlobalConfig gc = GetConfig([Server]);
		PerforceLoadBalancer plb = Create(gc, GetHealthCheckJsonForStatus(PerforceServerStatus.Unhealthy));
		plb._p4InfoProbeOverride = CreateProbeStub(PerforceServerStatus.Healthy);
		await plb.UpdateHealthTestOnlyAsync("myCluster", Server, "http://stub-handler-is-used", CancellationToken.None);
		IPerforceServer server = (await plb.GetServersAsync(CancellationToken.None)).First();
		Assert.AreEqual(PerforceServerStatus.Unhealthy, server.Status);
	}

	[TestMethod]
	public async Task StatusUnknownViaHttpKeepsP4StatusAsync()
	{
		// A health-check response without the expected checker (or with a short body) yields Unknown,
		// which must not override a healthy "p4 info" result
		const string Server = "server1:1666";
		GlobalConfig gc = GetConfig([Server]);
		PerforceLoadBalancer plb = Create(gc, """{"results": []}""");
		plb._p4InfoProbeOverride = CreateProbeStub(PerforceServerStatus.Healthy);
		await plb.UpdateHealthTestOnlyAsync("myCluster", Server, "http://stub-handler-is-used", CancellationToken.None);
		IPerforceServer server = (await plb.GetServersAsync(CancellationToken.None)).First();
		Assert.AreEqual(PerforceServerStatus.Healthy, server.Status);
	}

	[TestMethod]
	public async Task HungProbeDoesNotBlockTickAsync()
	{
		const string HungServer = "hung-server:1666";
		const string GoodServer = "good-server:1666";
		GlobalConfig gc = GetConfig([HungServer, GoodServer]);
		PerforceLoadBalancer plb = Create(gc, "");
		plb._healthCheckTimeout = TimeSpan.FromSeconds(2.0);

		// A probe that never completes and ignores cancellation, like the native client connecting to a
		// server that accepts connections but never responds
		plb._p4InfoProbeOverride = (serverAndPort, cancellationToken) =>
			serverAndPort.Equals(HungServer, StringComparison.Ordinal)
				? new TaskCompletionSource<PerforceLoadBalancer.ServerHealth>().Task
				: Task.FromResult(new PerforceLoadBalancer.ServerHealth(PerforceServerStatus.Healthy, "Stubbed healthy probe"));

		await RunTickGuardedAsync(plb);

		List<IPerforceServer> servers = await plb.GetServersAsync(CancellationToken.None);
		IPerforceServer hungServer = servers.First(x => x.ServerAndPort.Equals(HungServer, StringComparison.Ordinal));
		IPerforceServer goodServer = servers.First(x => x.ServerAndPort.Equals(GoodServer, StringComparison.Ordinal));
		Assert.AreEqual(PerforceServerStatus.Unhealthy, hungServer.Status);
		StringAssert.Contains(hungServer.Detail, "timed out", StringComparison.Ordinal);
		Assert.AreEqual(PerforceServerStatus.Healthy, goodServer.Status);

		// The hung server must also surface through the subsystem health monitor
		Assert.AreEqual(HealthStatus.Unhealthy, _healthMonitor.Updates.Last().result);
	}

	[TestMethod]
	public async Task HungProbeHonoringCancellationDoesNotBlockTickAsync()
	{
		const string HungServer = "hung-server:1666";
		const string GoodServer = "good-server:1666";
		GlobalConfig gc = GetConfig([HungServer, GoodServer]);
		PerforceLoadBalancer plb = Create(gc, "");
		plb._healthCheckTimeout = TimeSpan.FromSeconds(2.0);

		// A probe that hangs until its cancellation token fires (e.g. a hung command on the managed client)
		plb._p4InfoProbeOverride = async (serverAndPort, cancellationToken) =>
		{
			if (serverAndPort.Equals(HungServer, StringComparison.Ordinal))
			{
				await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
			}
			return new PerforceLoadBalancer.ServerHealth(PerforceServerStatus.Healthy, "Stubbed healthy probe");
		};

		await RunTickGuardedAsync(plb);

		List<IPerforceServer> servers = await plb.GetServersAsync(CancellationToken.None);
		IPerforceServer hungServer = servers.First(x => x.ServerAndPort.Equals(HungServer, StringComparison.Ordinal));
		IPerforceServer goodServer = servers.First(x => x.ServerAndPort.Equals(GoodServer, StringComparison.Ordinal));
		Assert.AreEqual(PerforceServerStatus.Unhealthy, hungServer.Status);
		StringAssert.Contains(hungServer.Detail, "timed out", StringComparison.Ordinal);
		Assert.AreEqual(PerforceServerStatus.Healthy, goodServer.Status);
	}

	[TestMethod]
	public async Task ManyHungServersTickIsBoundedByOneProbeDeadlineAsync()
	{
		// The probe phase is bounded by the slowest single probe, not the sum across servers: a tick over
		// many simultaneously hung servers must complete in about one probe deadline
		string[] hungServers = Enumerable.Range(0, 16).Select(x => $"hung-server-{x}:1666").ToArray();
		GlobalConfig gc = GetConfig(hungServers);
		PerforceLoadBalancer plb = Create(gc, "");
		plb._healthCheckTimeout = TimeSpan.FromSeconds(2.0);
		plb._p4InfoProbeOverride = (serverAndPort, cancellationToken) => new TaskCompletionSource<PerforceLoadBalancer.ServerHealth>().Task;

		Stopwatch timer = Stopwatch.StartNew();
		await RunTickGuardedAsync(plb);
		timer.Stop();

		// Sequential probing would take 16 x 2s = 32s; allow generous slack over the single 2s deadline
		Assert.IsTrue(timer.Elapsed < TimeSpan.FromSeconds(16.0), $"Tick took {timer.Elapsed}; hung probes are not running in parallel");

		List<IPerforceServer> servers = await plb.GetServersAsync(CancellationToken.None);
		Assert.AreEqual(hungServers.Length, servers.Count);
		Assert.IsTrue(servers.All(x => x.Status == PerforceServerStatus.Unhealthy));
	}

	[TestMethod]
	public async Task HungProbesAreCappedAndRecoverAsync()
	{
		const string HungServer = "hung-server:1666";
		const string GoodServer = "good-server:1666";
		GlobalConfig gc = GetConfig([HungServer, GoodServer]);
		PerforceLoadBalancer plb = Create(gc, "");
		plb._healthCheckTimeout = TimeSpan.FromSeconds(2.0);

		// Probes against the hung server never complete and ignore cancellation until 'recovered' is set;
		// count invocations per server and keep the stuck tasks so they can be completed later
		bool recovered = false;
		int numHungProbes = 0;
		int numGoodProbes = 0;
		List<TaskCompletionSource<PerforceLoadBalancer.ServerHealth>> stuckProbes = [];
		plb._p4InfoProbeOverride = (serverAndPort, cancellationToken) =>
		{
			if (serverAndPort.Equals(HungServer, StringComparison.Ordinal) && !recovered)
			{
				Interlocked.Increment(ref numHungProbes);
				TaskCompletionSource<PerforceLoadBalancer.ServerHealth> stuckProbe = new();
				lock (stuckProbes)
				{
					stuckProbes.Add(stuckProbe);
				}
				return stuckProbe.Task;
			}
			Interlocked.Increment(ref numGoodProbes);
			return Task.FromResult(new PerforceLoadBalancer.ServerHealth(PerforceServerStatus.Healthy, "Stubbed healthy probe"));
		};

		// Abandoned probes accumulate for the first three ticks; after that the hung server is only probed
		// once per retry interval (the FakeClock does not advance, so not within this test) while the healthy
		// server keeps being probed every tick
		for (int tick = 0; tick < 5; tick++)
		{
			await RunTickGuardedAsync(plb);
		}
		Assert.AreEqual(3, numHungProbes);
		Assert.AreEqual(5, numGoodProbes);

		// The hung server keeps the unhealthy status written when its probes timed out
		List<IPerforceServer> servers = await plb.GetServersAsync(CancellationToken.None);
		Assert.AreEqual(PerforceServerStatus.Unhealthy, servers.First(x => x.ServerAndPort.Equals(HungServer, StringComparison.Ordinal)).Status);
		Assert.AreEqual(PerforceServerStatus.Healthy, servers.First(x => x.ServerAndPort.Equals(GoodServer, StringComparison.Ordinal)).Status);

		// Let the server recover and the stuck probes finally terminate (e.g. the OS reclaiming the
		// connections); the in-flight count drains on a continuation, so wait for it
		recovered = true;
		lock (stuckProbes)
		{
			stuckProbes.ForEach(x => x.TrySetCanceled());
		}
		for (int attempt = 0; plb.GetNumInFlightProbesTestOnly(HungServer) > 0; attempt++)
		{
			Assert.IsTrue(attempt < 500, "In-flight probe count did not drain after the stuck probes completed");
			await Task.Delay(10);
		}

		// Probing resumes at the normal cadence and the recovered server becomes healthy again. Both servers
		// now take the healthy-probe path, so the count increases by two.
		await RunTickGuardedAsync(plb);
		Assert.AreEqual(3, numHungProbes);
		Assert.AreEqual(7, numGoodProbes);
		servers = await plb.GetServersAsync(CancellationToken.None);
		Assert.AreEqual(PerforceServerStatus.Healthy, servers.First(x => x.ServerAndPort.Equals(HungServer, StringComparison.Ordinal)).Status);
	}

	[TestMethod]
	public async Task ShutdownCancellationDoesNotMarkServersUnhealthyAsync()
	{
		const string Server = "server1:1666";
		GlobalConfig gc = GetConfig([Server]);
		PerforceLoadBalancer plb = Create(gc, "");

		using CancellationTokenSource shutdownSource = new();
		TaskCompletionSource probeStarted = new(TaskCreationOptions.RunContinuationsAsynchronously);
		plb._p4InfoProbeOverride = async (serverAndPort, cancellationToken) =>
		{
			probeStarted.TrySetResult();
			await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
			return new PerforceLoadBalancer.ServerHealth(PerforceServerStatus.Healthy, "Stubbed healthy probe");
		};

		Task tickTask = plb.TickInternalTestOnlyAsync(shutdownSource.Token).AsTask();
		await probeStarted.Task;
		await shutdownSource.CancelAsync();
		try
		{
			await tickTask;
		}
		catch (OperationCanceledException)
		{
			// Expected; the tick was cancelled by shutdown
		}

		// Shutdown cancellation must not be mistaken for a probe timeout: no unhealthy/timed-out status may
		// be written, and no subsystem health update may be reported
		IPerforceServer server = (await plb.GetServersAsync(CancellationToken.None)).First();
		Assert.AreEqual(PerforceServerStatus.Unknown, server.Status);
		Assert.IsFalse(server.Detail != null && server.Detail.Contains("timed out", StringComparison.Ordinal));
		Assert.AreEqual(0, _healthMonitor.Updates.Count);
	}

	[TestMethod]
	public async Task TickDeadlineDoesNotWedgeTickerAsync()
	{
		const string Server = "server1:1666";
		GlobalConfig gc = GetConfig([Server]);
		PerforceLoadBalancer plb = Create(gc, "");

		// Make the whole-tick deadline fire long before the per-probe deadline, with a probe that never
		// completes and ignores cancellation
		plb._tickTimeout = TimeSpan.FromMilliseconds(500.0);
		plb._healthCheckTimeout = TimeSpan.FromSeconds(30.0);
		plb._p4InfoProbeOverride = (serverAndPort, cancellationToken) => new TaskCompletionSource<PerforceLoadBalancer.ServerHealth>().Task;

		// The tick must complete without throwing when its deadline fires, and report the subsystem as
		// degraded rather than leaving the previously reported health in place
		await RunTickGuardedAsync(plb);
		Assert.AreNotEqual(0, _healthMonitor.Updates.Count);
		Assert.AreEqual(HealthStatus.Degraded, _healthMonitor.Updates.Last().result);
	}

	[TestMethod]
	public async Task RefreshFailureKeepsPreviousEntriesAsync()
	{
		const string SlowServer = "slow-dns:1666";
		const string BadServer = "bad-dns:1666";
		const string GoodServer = "good-dns:1666";
		GlobalConfig gc = GetConfigWithClusterName("myCluster", resolveDns: true, SlowServer, BadServer, GoodServer);
		PerforceLoadBalancer plb = Create(gc, "");
		plb._updateServerTimeout = TimeSpan.FromMilliseconds(200.0);
		plb._p4InfoProbeOverride = CreateProbeStub(PerforceServerStatus.Healthy);

		// DNS that never completes for one server (ignoring cancellation), fails for another and resolves
		// for the third
		plb._dnsResolveOverride = (hostName, cancellationToken) => hostName switch
		{
			"slow-dns" => new TaskCompletionSource<IPAddress[]>().Task,
			"good-dns" => Task.FromResult<IPAddress[]>([IPAddress.Loopback]),
			_ => throw new InvalidOperationException("Stubbed DNS failure"),
		};

		// Seed a previous entry for the slow server, then tick: the slow server keeps its previous entry,
		// the failed server (no previous entry) stays absent, and the resolving server gets a fresh entry
		await plb.UpdateHealthTestOnlyAsync("myCluster", SlowServer, null, CancellationToken.None);
		await RunTickGuardedAsync(plb);

		List<IPerforceServer> servers = await plb.GetServersAsync(CancellationToken.None);
		Assert.AreEqual(2, servers.Count);
		IPerforceServer slowServer = servers.First(x => x.ServerAndPort.Equals(SlowServer, StringComparison.Ordinal));
		IPerforceServer goodServer = servers.First(x => x.BaseServerAndPort.Equals(GoodServer, StringComparison.Ordinal));
		Assert.AreEqual(PerforceServerStatus.Healthy, slowServer.Status);
		Assert.AreEqual("127.0.0.1:1666", goodServer.ServerAndPort);
		Assert.AreEqual(PerforceServerStatus.Healthy, goodServer.Status);
	}

	[TestMethod]
	public async Task ShutdownCancellationDuringRefreshAsync()
	{
		GlobalConfig gc = GetConfigWithClusterName("myCluster", resolveDns: true, "dns-server:1666");
		PerforceLoadBalancer plb = Create(gc, "");
		plb._dnsResolveOverride = async (hostName, cancellationToken) =>
		{
			await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
			return [];
		};

		// Cancel before the tick: the refresh observes shutdown rather than a timeout, and the tick aborts
		// without writing anything
		using CancellationTokenSource shutdownSource = new();
		await shutdownSource.CancelAsync();
		try
		{
			await plb.TickInternalTestOnlyAsync(shutdownSource.Token);
			Assert.Fail("Tick should have observed cancellation");
		}
		catch (OperationCanceledException)
		{
		}
		Assert.AreEqual(0, _healthMonitor.Updates.Count);
	}

	[TestMethod]
	public async Task StaleHealthyServerDemotedToDegradedAsync()
	{
		const string Server = "server1:1666";
		GlobalConfig gc = GetConfig([Server]);
		PerforceLoadBalancer plb = Create(gc, "");
		plb._p4InfoProbeOverride = CreateProbeStub(PerforceServerStatus.Healthy);

		await plb.UpdateHealthTestOnlyAsync("myCluster", Server, null, CancellationToken.None);
		Assert.AreEqual(PerforceServerStatus.Healthy, (await plb.GetServersAsync(CancellationToken.None)).First().Status);

		// A healthy server that has not been updated for more than 7.5 minutes is reported as degraded
		await Clock.AdvanceAsync(TimeSpan.FromMinutes(8.0));
		IPerforceServer server = (await plb.GetServersAsync(CancellationToken.None)).First();
		Assert.AreEqual(PerforceServerStatus.Degraded, server.Status);
	}

	[TestMethod]
	public async Task GetServerReturnsHealthyCandidateAsync()
	{
		const string Server = "server1:1666";
		GlobalConfig gc = GetConfig([Server]);
		PerforceLoadBalancer plb = Create(gc, "");
		plb._p4InfoProbeOverride = CreateProbeStub(PerforceServerStatus.Healthy);
		await plb.UpdateHealthTestOnlyAsync("myCluster", Server, null, CancellationToken.None);

		IPerforceServer? server = await plb.GetServerAsync("myCluster", CancellationToken.None);
		Assert.IsNotNull(server);
		Assert.AreEqual(Server, server.ServerAndPort);

		// No server is returned for a cluster with no healthy candidates
		Assert.IsNull(await plb.GetServerAsync("someOtherCluster", CancellationToken.None));
	}

	[TestMethod]
	public async Task SelectServerSupportsRedisFiveAndPreservesTtlAsync()
	{
		const string Cluster = "myCluster";
		const string Server = "server1:1666";
		const string Key = "redis-five-compatibility";
		GlobalConfig gc = GetConfigWithClusterName(Cluster, resolveDns: false, Server);
		PerforceCluster cluster = gc.Plugins.GetBuildConfig().PerforceClusters.Single();
		PerforceLoadBalancer plb = Create(gc, "");
		plb._p4InfoProbeOverride = CreateProbeStub(PerforceServerStatus.Healthy);
		await plb.UpdateHealthTestOnlyAsync(Cluster, Server, null, CancellationToken.None);

		IDatabase redis = GetRedisServiceSingleton().GetDatabase();
		RedisKey redisKey = $"perforce-lb:{Key}";
		await redis.StringSetAsync(redisKey, Server, expiry: TimeSpan.FromMinutes(10.0));
		TimeSpan? ttlBefore = await redis.KeyTimeToLiveAsync(redisKey);

		IPerforceServer? reusedServer = await plb.SelectServerAsync(Key, cluster, [], CancellationToken.None);
		TimeSpan? ttlAfter = await redis.KeyTimeToLiveAsync(redisKey);
		Assert.AreEqual(Server, reusedServer?.ServerAndPort);
		Assert.IsNotNull(ttlBefore);
		Assert.IsNotNull(ttlAfter);
		Assert.IsTrue(ttlAfter <= ttlBefore, $"TTL increased from {ttlBefore} to {ttlAfter}");
		Assert.IsTrue(ttlAfter > ttlBefore - TimeSpan.FromSeconds(30.0), $"TTL was reset or removed: {ttlBefore} -> {ttlAfter}");

		await redis.StringSetAsync(redisKey, "stale-server:1666", expiry: TimeSpan.FromMinutes(10.0));
		IPerforceServer? replacementServer = await plb.SelectServerAsync(Key, cluster, [], CancellationToken.None);
		Assert.AreEqual(Server, replacementServer?.ServerAndPort);
		Assert.AreEqual(Server, (string?)await redis.StringGetAsync(redisKey));
		TimeSpan? replacementTtl = await redis.KeyTimeToLiveAsync(redisKey);
		Assert.IsNotNull(replacementTtl);
		Assert.IsTrue(replacementTtl > TimeSpan.FromHours(23.0), $"Expected a fresh one-day TTL, got {replacementTtl}");

		await redis.KeyDeleteAsync(redisKey);
		IPerforceServer? newServer = await plb.SelectServerAsync(Key, cluster, [], CancellationToken.None);
		Assert.AreEqual(Server, newServer?.ServerAndPort);
		Assert.AreEqual(Server, (string?)await redis.StringGetAsync(redisKey));
		TimeSpan? newTtl = await redis.KeyTimeToLiveAsync(redisKey);
		Assert.IsNotNull(newTtl);
		Assert.IsTrue(newTtl > TimeSpan.FromHours(23.0), $"Expected a fresh one-day TTL, got {newTtl}");
	}

	[TestMethod]
	public async Task ServersAddRemoveUpAsync()
	{
		const string Server1 = "server1:1666";
		const string Server2 = "server2:1666";
		GlobalConfig gc = GetConfig([Server1]);
		PerforceLoadBalancer plb = Create(gc, GetHealthCheckJsonForStatus(PerforceServerStatus.Healthy));
		plb._p4InfoProbeOverride = CreateProbeStub(PerforceServerStatus.Healthy);

		// No servers before first tick
		Assert.AreEqual(0, (await plb.GetServersAsync(CancellationToken.None)).Count);

		// Servers are updated after first tick
		await plb.TickInternalTestOnlyAsync(CancellationToken.None);
		List<IPerforceServer> servers = await plb.GetServersAsync(CancellationToken.None);
		Assert.AreEqual(1, servers.Count);
		Assert.AreEqual(Server1, servers[0].ServerAndPort);

		// Add another server
		gc.Plugins.GetBuildConfig().PerforceClusters = [CreateCluster(Server1, Server2)];
		await plb.TickInternalTestOnlyAsync(CancellationToken.None);
		servers = await plb.GetServersAsync(CancellationToken.None);
		Assert.AreEqual(2, servers.Count);
		Assert.AreEqual(Server1, servers[0].ServerAndPort);
		Assert.AreEqual(Server2, servers[1].ServerAndPort);

		// Remove a server
		gc.Plugins.GetBuildConfig().PerforceClusters = [CreateCluster(Server2)];
		await plb.TickInternalTestOnlyAsync(CancellationToken.None);
		servers = await plb.GetServersAsync(CancellationToken.None);
		Assert.AreEqual(1, servers.Count);
		Assert.AreEqual(Server2, servers[0].ServerAndPort);
	}

	internal static GlobalConfig GetConfig(params string[] perforceHosts)
	{
		PerforceCluster perforceCluster = CreateCluster(perforceHosts);
		GlobalConfig gc = new();
		gc.Plugins.AddBuildConfig(new BuildConfig());
		gc.Plugins.GetBuildConfig().PerforceClusters = [perforceCluster];
		return gc;
	}

	private static PerforceCluster CreateCluster(params string[] perforceHosts)
	{
		return new PerforceCluster { Servers = perforceHosts.Select(x => new PerforceServer { ServerAndPort = x }).ToList() };
	}

	private static GlobalConfig GetConfigWithClusterName(string clusterName, bool resolveDns, params string[] perforceHosts)
	{
		PerforceCluster cluster = new()
		{
			Name = clusterName,
			Servers = perforceHosts.Select(x => new PerforceServer { ServerAndPort = x, ResolveDns = resolveDns }).ToList()
		};
		GlobalConfig gc = new();
		gc.Plugins.AddBuildConfig(new BuildConfig());
		gc.Plugins.GetBuildConfig().PerforceClusters = [cluster];
		return gc;
	}

	private static Func<string, CancellationToken, Task<PerforceLoadBalancer.ServerHealth>> CreateProbeStub(PerforceServerStatus status)
	{
		return (serverAndPort, cancellationToken) => Task.FromResult(new PerforceLoadBalancer.ServerHealth(status, $"Stubbed {status} probe"));
	}

	/// <summary>
	/// Runs a tick with a wall-clock guard, so a hang regression fails the test instead of stalling it
	/// </summary>
	private static async Task RunTickGuardedAsync(PerforceLoadBalancer plb)
	{
		Task tickTask = plb.TickInternalTestOnlyAsync(CancellationToken.None).AsTask();
		Task completedTask = await Task.WhenAny(tickTask, Task.Delay(TimeSpan.FromSeconds(30.0)));
		Assert.AreSame(tickTask, completedTask, "Tick did not complete; a hung health probe blocked it");
		await tickTask;
	}

	private static string GetHealthCheckJsonForStatus(PerforceServerStatus status)
	{
		return status switch
		{
			PerforceServerStatus.Healthy => GetHealthCheckJson("green"),
			PerforceServerStatus.Degraded => GetHealthCheckJson("yellow"),
			PerforceServerStatus.Unhealthy => GetHealthCheckJson("red"),
			_ => GetHealthCheckJson("this-is-not-valid"),
		};
	}

	private static string GetHealthCheckJson(string output)
	{
		string result = """{"checker": "edge_traffic_lights", "output": "%OUTPUT%"}""".Replace("%OUTPUT%", output, StringComparison.Ordinal);
		return """{"results": [%RESULT%]}""".Replace("%RESULT%", result, StringComparison.Ordinal);
	}

	private static void CheckPerforceServerIsSet()
	{
		if (String.IsNullOrEmpty(PerforceHostname))
		{
			Assert.Inconclusive($"Set {nameof(PerforceHostname)} to a valid Perforce server to run load balancer tests");
		}
	}

	private PerforceLoadBalancer Create(GlobalConfig gc, string httpCheckResponse)
	{
#pragma warning disable CA2000 // Dispose objects before losing scope
		HttpClient httpClient = new(new HttpMessageHandlerStub(HttpStatusCode.OK, httpCheckResponse));
		return new(MongoService, GetRedisServiceSingleton(), LeaseCollection, Clock, httpClient, new TestOptionsMonitor<BuildConfig>(gc.Plugins.GetBuildConfig()), _healthMonitor, Tracer, _logger);
#pragma warning restore CA2000 // Dispose objects before losing scope
	}
}
