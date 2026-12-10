// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.Metrics;
using System.Globalization;
using System.Net;
using EpicGames.Horde.Commits;
using EpicGames.Horde.Streams;
using EpicGames.Perforce;
using EpicGames.Redis;
using HordeServer.Acls;
using HordeServer.Plugins;
using HordeServer.Projects;
using HordeServer.Server;
using HordeServer.Streams;
using HordeServer.VersionControl.Perforce;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace HordeServer.Tests.Perforce;

/// <summary>
/// Runs the commit cache update, and the Perforce service it extends, against a fake Perforce connection, to check the ingestion
/// metrics and the server that commands are tagged with
/// </summary>
[TestClass]
public sealed class PerforceServiceCacheMetricsTests : BuildTestSetup
{
	/// <summary>
	/// Output which calls back once the caller has finished with it
	/// </summary>
	sealed class NotifyingOutput(IPerforceOutput inner, Action onDisposed) : IPerforceOutput
	{
		public ReadOnlyMemory<byte> Data => inner.Data;
		public Task<bool> ReadAsync(CancellationToken token) => inner.ReadAsync(token);
		public void Discard(int numBytes) => inner.Discard(numBytes);

		public async ValueTask DisposeAsync()
		{
			await inner.DisposeAsync();
			onDisposed();
		}
	}

	/// <summary>
	/// State of the fake Perforce server
	/// </summary>
	sealed class FakePerforceServer
	{
		/// <summary>
		/// Changes returned by the 'changes' command, newest first: the changes submitted since the previous update
		/// </summary>
		public int[] NewChanges { get; set; } = [11, 10];

		/// <summary>
		/// Whether describing a change fails
		/// </summary>
		public bool DescribeFails { get; set; } = true;

		/// <summary>
		/// Time at which every change was submitted
		/// </summary>
		public DateTime SubmitTimeUtc { get; set; } = DateTime.UtcNow;

		/// <summary>
		/// User who submitted every change which is described successfully
		/// </summary>
		public string Author { get; set; } = "dev.user";

		/// <summary>
		/// Error thrown when looking up a user, as when the server cannot be reached
		/// </summary>
		public Exception? UserLookupError { get; set; }

		/// <summary>
		/// Address of the edge server which the workspace of every change is bound to, or null if workspaces are not bound to one
		/// </summary>
		public string? EdgeServerAddress { get; set; }

		/// <summary>
		/// Changes passed to each 'describe' command
		/// </summary>
		public List<int[]> DescribedChanges { get; } = new List<int[]>();
	}

	/// <summary>
	/// Answers the commands issued by a commit cache update, and by the other service calls made by these tests. By default, there
	/// are two newly submitted changes, which both fail to describe.
	/// </summary>
	/// <param name="server">State of the server</param>
	/// <param name="settings">Settings the connection was opened with</param>
	/// <param name="onCommandCompleted">Called with the name of each command once its output has been disposed</param>
	sealed class FakePerforceConnection(FakePerforceServer server, IPerforceSettings settings, Action<string>? onCommandCompleted) : IPerforceConnection
	{
		const string EdgeServerId = "edge";

		public IPerforceSettings Settings { get; } = settings;
		public ILogger Logger => NullLogger.Instance;
		public Tracer Tracer => TracerProvider.Default.GetTracer("test");

		public IPerforceOutput Command(string command, IReadOnlyList<string> arguments, IReadOnlyList<string>? fileArguments, byte[]? inputData, string? promptResponse, bool interceptIo)
		{
			long time = new DateTimeOffset(server.SubmitTimeUtc, TimeSpan.Zero).ToUnixTimeSeconds();
			byte[] output = command switch
			{
				"changes" => [.. server.NewChanges.SelectMany(x => CreateChangeRecord(x, time))],
				"info" => MarshalledRecords.Create(("code", "stat"), ("userName", "svc.user"), ("serverAddress", "localhost:1666"), ("caseHandling", "sensitive")),
				"describe" => Describe(arguments, time),
				"user" => throw server.UserLookupError ?? new NotSupportedException("Unexpected user lookup"),
				"change" when arguments[0] == "-o" => CreateChangeSpecRecord(arguments[^1]),
				"change" when arguments[0] == "-d" => CreateInfoRecord($"Change {arguments[^1]} deleted."),
				"client" when arguments[0] == "-o" => CreateClientRecord(arguments[^1]),
				"client" when arguments[0] == "-i" => CreateInfoRecord("Client saved."),
				"server" when arguments[0] == "-o" => CreateServerRecord(arguments[^1]),
				"shelve" when arguments[0] == "-d" => CreateInfoRecord("Shelved files deleted."),
				_ => throw new NotSupportedException($"Unexpected command '{command}'")
			};
			return new NotifyingOutput(PerforceOutput.FromData(output), () => onCommandCompleted?.Invoke(command));
		}

		byte[] Describe(IReadOnlyList<string> arguments, long time)
		{
			int[] changes = arguments.Where(x => !x.StartsWith('-')).Select(x => Int32.Parse(x, CultureInfo.InvariantCulture)).ToArray();
			server.DescribedChanges.Add(changes);
			return [.. changes.SelectMany(x => server.DescribeFails ? CreateDescribeError() : CreateDescribeRecord(x, time, server.Author))];
		}

		// Pending change owned by the workspace below, as returned by 'change -o'
		byte[] CreateChangeSpecRecord(string change)
			=> MarshalledRecords.Create(("code", "stat"), ("Change", change), ("Client", "dev-ws"), ("User", server.Author), ("Status", "pending"), ("Type", "public"), ("Description", $"Change {change}"));

		// Workspace owning every change, as returned by 'client -o'
		byte[] CreateClientRecord(string client)
		{
			List<(string, string)> fields = [("code", "stat"), ("Client", client), ("Owner", server.Author), ("Root", $"/tmp/{client}"), ("Options", "noallwrite noclobber nocompress unlocked nomodtime normdir"),
				("SubmitOptions", "submitunchanged"), ("LineEnd", "local"), ("View0", $"//Test/Main/... //{client}/...")];
			if (server.EdgeServerAddress != null)
			{
				fields.Add(("ServerID", EdgeServerId));
			}
			return MarshalledRecords.Create([.. fields]);
		}

		// Edge server which the workspace is bound to, as returned by 'server -o'
		byte[] CreateServerRecord(string serverId)
			=> MarshalledRecords.Create(("code", "stat"), ("ServerID", serverId), ("Type", "server"), ("Address", server.EdgeServerAddress ?? throw new NotSupportedException("No edge server")));

		static byte[] CreateInfoRecord(string data)
			=> MarshalledRecords.Create(("code", "info"), ("data", data));

		static byte[] CreateChangeRecord(int change, long time)
			=> MarshalledRecords.Create(("code", "stat"), ("change", change.ToString(CultureInfo.InvariantCulture)), ("time", time.ToString(CultureInfo.InvariantCulture)), ("user", "dev.user"), ("client", "dev-ws"),
				("status", "submitted"), ("changeType", "public"), ("desc", $"Change {change}"));

		static byte[] CreateDescribeRecord(int change, long time, string author)
			=> MarshalledRecords.Create(("code", "stat"), ("change", change.ToString(CultureInfo.InvariantCulture)), ("time", time.ToString(CultureInfo.InvariantCulture)), ("user", author), ("client", "dev-ws"),
				("status", "submitted"), ("changeType", "public"), ("desc", $"Change {change}"), ("path", "//Test/Main/..."),
				("depotFile0", "//Test/Main/file.txt"), ("action0", "edit"), ("type0", "text"), ("rev0", "2"));

		static byte[] CreateDescribeError()
			=> MarshalledRecords.Create(("code", "error"), ("data", "Failed to describe change"), ("severity", "3"), ("generic", "1"));

		public PerforceRecord CreateRecord(List<KeyValuePair<string, object>> fields) => PerforceRecord.FromFields(fields, false); // serializes the input of 'client -i'

		public void Dispose() { }
	}

	sealed class TestPerforceServiceCache(PerforceLoadBalancer loadBalancer, BuildTestSetup setup, IOptions<BuildServerConfig> settings, IOptionsMonitor<BuildConfig> buildConfig, Meter meter, Action<string>? onCommandCompleted)
		: PerforceServiceCache(loadBalancer, setup.MongoService, setup.GetRedisServiceSingleton(), setup.DowntimeService, setup.UserCollection, setup.Clock, settings, buildConfig,
			new TelemetryWriterStub(), meter, TracerProvider.Default.GetTracer("test"), NullLogger<PerforceService>.Instance)
	{
		/// <summary>
		/// State of the server answering the commands
		/// </summary>
		public FakePerforceServer Server { get; } = new FakePerforceServer();

		/// <summary>
		/// Error thrown when connecting, as when the server cannot be reached
		/// </summary>
		public Exception? ConnectError { get; set; }

		/// <summary>
		/// Address of each connection opened, in order
		/// </summary>
		public List<string> ConnectedServers { get; } = new List<string>();

#pragma warning disable CA2000 // Dispose objects before losing scope; the caller owns the connection
		protected override Task<IPerforceConnection> CreateConnectionAsync(PerforceSettings settings)
		{
			ConnectedServers.Add(settings.ServerAndPort);
			return (ConnectError != null) ? Task.FromException<IPerforceConnection>(ConnectError) : Task.FromResult<IPerforceConnection>(new FakePerforceConnection(Server, settings, onCommandCompleted));
		}
#pragma warning restore CA2000
	}

	static StreamConfig CreateStreamConfig()
		=> new() { Id = new StreamId("test-main"), Name = "//Test/Main", ClusterName = "MyCluster" };

	static PerforceServiceCache.StreamInfo CreateStreamInfo(StreamConfig streamConfig)
		=> new(streamConfig, new PerforceViewMap([new PerforceViewMapEntry(true, streamConfig.Name + "/...", "...")]), new PerforceChangeView());

	static BuildConfig CreateBuildConfig(StreamConfig streamConfig, bool resolveDns = false)
	{
		PerforceCluster perforceCluster = new()
		{
			Name = streamConfig.ClusterName,
			Servers = [new PerforceServer { ServerAndPort = "localhost:1666", ResolveDns = resolveDns }],
			Credentials = [new PerforceCredentials { UserName = "svc.user", Password = null, Ticket = "ticket" }]
		};

		BuildConfig buildConfig = new();
		buildConfig.Projects.Add(new ProjectConfig { Streams = [streamConfig] });
		buildConfig.PerforceClusters = [perforceCluster];

		GlobalConfig globalConfig = new();
		globalConfig.Plugins.AddBuildConfig(buildConfig);
		globalConfig.Plugins.AddComputeConfig(new ComputeConfig());
		globalConfig.PostLoad(new ServerSettings(), Array.Empty<ILoadedPlugin>(), Array.Empty<IDefaultAclModifier>());
		return buildConfig;
	}

	PerforceLoadBalancer CreateLoadBalancer(BuildConfig buildConfig)
	{
#pragma warning disable CA2000 // Dispose objects before losing scope
		HttpClient httpClient = new(new HttpMessageHandlerStub(HttpStatusCode.OK, "notUsed"));
#pragma warning restore CA2000
		return new PerforceLoadBalancer(MongoService, GetRedisServiceSingleton(), LeaseCollection, Clock, httpClient, new TestOptionsMonitor<BuildConfig>(buildConfig),
			new FakeHealthMonitor<PerforceLoadBalancer>(), Tracer, NullLogger<PerforceLoadBalancer>.Instance);
	}

	TestPerforceServiceCache CreateCache(PerforceLoadBalancer loadBalancer, BuildConfig buildConfig, Meter meter, Action<string>? onCommandCompleted = null)
		=> new TestPerforceServiceCache(loadBalancer, this, new TestOptions<BuildServerConfig>(new BuildServerConfig()), new TestOptionsMonitor<BuildConfig>(buildConfig), meter, onCommandCompleted);

	[TestMethod]
	public async Task NewChangesWhichFailToDescribeAreCountedAsSkippedAsync()
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.commits.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);

		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);

		// Both newly fetched changes failed to describe: they are skipped for good, and nothing is ingested
		IReadOnlyList<RecordedMeasurement> skipped = recorder.Get("horde.commits.ingest.skipped");
		Assert.AreEqual(2, skipped.Count);
		Assert.IsTrue(skipped.All(x => x.GetTag("cluster") == "MyCluster" && x.GetTag("reason") == "describe_failed"));
		Assert.AreEqual(0, recorder.Get("horde.commits.ingested").Count);

		// The poll itself completed, so the poll timestamp still advances; the skipped counter is what reports the failures
		recorder.RecordObservableInstruments();
		Assert.AreEqual("MyCluster", recorder.Get("horde.commits.last_poll_timestamp").Single().GetTag("cluster"));
	}

	[TestMethod]
	[DataRow(1, false, DisplayName = "Change submitted since the previous poll")]
	[DataRow(250, true, DisplayName = "Cache reset by too many changes submitted since the previous poll")]
	public async Task IngestDelayIsRecordedForChangesSubmittedSinceThePreviousPollAsync(int numNewChanges, bool expectReset)
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.commits.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);
		cache.Server.DescribeFails = false;
		await UserCollection.FindOrAddUserByLoginAsync("dev.user");

		// The first sync adds changes submitted before the cluster was polled, which are not counted
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);

		// The next poll fetches changes submitted an hour ago, newest first. Fetching as many changes as a poll can resets the
		// cache: older changes may be missing, but the fetched ones are the newest, so their delay is still recorded.
		cache.Server.NewChanges = Enumerable.Range(12, numNewChanges).Reverse().ToArray();
		cache.Server.SubmitTimeUtc = Clock.UtcNow;
		Clock.UtcNow += TimeSpan.FromHours(1.0);
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);

		Assert.AreEqual(numNewChanges, recorder.Get("horde.commits.ingested").Count);

		// Perforce reports the submit time in whole seconds
		IReadOnlyList<RecordedMeasurement> delays = recorder.Get("horde.commits.ingest.delay");
		Assert.AreEqual(numNewChanges, delays.Count);
		Assert.IsTrue(delays.All(x => x.Value >= 3600.0 && x.Value < 3601.0 && x.GetTag("stream") == "test-main"));

		IReadOnlyList<RecordedMeasurement> resets = recorder.Get("horde.commits.ingest.resets");
		Assert.AreEqual(expectReset ? 1 : 0, resets.Count);
		Assert.IsTrue(resets.All(x => x.GetTag("cluster") == "MyCluster"));
	}

	[TestMethod]
	public async Task InitialSyncIsNotCountedAsIngestedOrAsAResetAsync()
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.commits.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);
		cache.Server.DescribeFails = false;
		await UserCollection.FindOrAddUserByLoginAsync("dev.user");

		// The server has more changes than a poll fetches, so the first sync of the cluster fetches as many as it can
		cache.Server.NewChanges = Enumerable.Range(1, 250).Reverse().ToArray();
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);

		// The changes were added, but they were submitted before the cluster was polled, and none were missed since a previous poll
		Assert.AreEqual(250, cache.Server.DescribedChanges.Sum(x => x.Length));
		Assert.AreEqual(0, recorder.Get("horde.commits.ingested").Count);
		Assert.AreEqual(0, recorder.Get("horde.commits.ingest.delay").Count);
		Assert.AreEqual(0, recorder.Get("horde.commits.ingest.resets").Count);
	}

	[TestMethod]
	public async Task ChangesSubmittedAfterAnEmptyInitialSyncAreCountedAsIngestedAsync()
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.commits.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);
		cache.Server.DescribeFails = false;
		await UserCollection.FindOrAddUserByLoginAsync("dev.user");

		// The server has no submitted changes yet when the cluster is first polled, as on a new server
		cache.Server.NewChanges = [];
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);
		Assert.AreEqual(0, cache.Server.DescribedChanges.Count);

		// The change fetched by the next poll was submitted since the first one, so it is new, as after any other poll
		cache.Server.NewChanges = [1];
		cache.Server.SubmitTimeUtc = Clock.UtcNow;
		Clock.UtcNow += TimeSpan.FromHours(1.0);
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);

		Assert.AreEqual(1, recorder.Get("horde.commits.ingested").Count);
		RecordedMeasurement delay = recorder.Get("horde.commits.ingest.delay").Single();
		Assert.IsTrue(delay.Value >= 3600.0 && delay.Value < 3601.0);
	}

	[TestMethod]
	public async Task RefreshedChangesAreNotCountedAsIngestedAgainAsync()
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.commits.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);
		cache.Server.DescribeFails = false;
		await UserCollection.FindOrAddUserByLoginAsync("dev.user");

		// After the first sync, the next update adds both newly submitted changes
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);
		cache.Server.NewChanges = [13, 12];
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);
		Assert.AreEqual(2, recorder.Get("horde.commits.ingested").Count);

		// Change 12 is modified (eg. its description is edited), so the next update adds it again; nothing new was submitted
		cache.Server.NewChanges = [];
		await GetRedisServiceSingleton().GetDatabase().SetAddAsync(PerforceServiceCache.GetRefreshSetKey(streamConfig.ClusterName), 12);
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);

		CollectionAssert.AreEqual(new[] { 12 }, cache.Server.DescribedChanges[^1]);
		Assert.AreEqual(2, recorder.Get("horde.commits.ingested").Count);
	}

	[TestMethod]
	public async Task NewChangesWhichFailToBeAddedAreCountedAsSkippedAsync()
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.commits.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);
		cache.Server.DescribeFails = false;
		await UserCollection.FindOrAddUserByLoginAsync("dev.user");
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);

		// The next update fetches new change 12 and refreshes modified change 11. Both now name an author Horde does not know yet,
		// and looking them up fails, so neither change can be added to the stream.
		cache.Server.NewChanges = [12];
		cache.Server.Author = "new.user";
		cache.Server.UserLookupError = new PerforceException("Connect to server failed; check $P4PORT.");
		await GetRedisServiceSingleton().GetDatabase().SetAddAsync(PerforceServiceCache.GetRefreshSetKey(streamConfig.ClusterName), 11);
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);
		CollectionAssert.AreEquivalent(new[] { 12, 11 }, cache.Server.DescribedChanges[^1]);

		// The new change is skipped for good, for the stream it could not be added to. The modified change was ingested before.
		RecordedMeasurement skipped = recorder.Get("horde.commits.ingest.skipped").Single();
		Assert.AreEqual("commit_failed", skipped.GetTag("reason"));
		Assert.AreEqual("MyCluster", skipped.GetTag("cluster"));
		Assert.AreEqual("test-main", skipped.GetTag("stream"));
		Assert.AreEqual(0, recorder.Get("horde.commits.ingested").Count);
	}

	[TestMethod]
	public async Task CommitMetricsAreNotRecordedWhenTheStateIsNotSavedAsync()
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.commits.");
		using CancellationTokenSource cancellationSource = new CancellationTokenSource();
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);

		// Cancel once the describe output has been read and disposed, so the update fails after the skipped changes are known
		// but before the state is saved. Cancelling any earlier could fail the describe itself, before there is anything to record.
		List<string> completedCommands = new List<string>();
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter, command =>
		{
			completedCommands.Add(command);
			if (command == "describe")
			{
				cancellationSource.Cancel();
			}
		});

		await Assert.ThrowsAsync<OperationCanceledException>(() => cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, cancellationSource.Token));

		// The describe completed, so the skipped changes were known: nothing between the describe and saving the state checks the token
		CollectionAssert.Contains(completedCommands, "describe");

		// MaxChange was not saved, so the next poll fetches the same changes again; recording them now would count them twice
		Assert.AreEqual(0, recorder.Get("horde.commits.ingest.skipped").Count);
		recorder.RecordObservableInstruments();
		Assert.AreEqual(0, recorder.Get("horde.commits.last_poll_timestamp").Count);

		// The next poll records the skipped changes, so they are counted once in all
		await cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None);
		Assert.AreEqual(2, recorder.Get("horde.commits.ingest.skipped").Count);
	}

	[TestMethod]
	[DataRow("MyCluster", true, DisplayName = "Cluster whose server cannot be reached keeps reporting its last poll time")]
	[DataRow("OtherCluster", false, DisplayName = "Cluster removed from the config stops reporting its poll time")]
	public async Task LastPollTimeIsReportedWhileTheClusterIsConfiguredAsync(string configuredClusterName, bool expectReported)
	{
		StreamConfig streamConfig = new() { Id = new StreamId("test-main"), Name = "//Test/Main", ClusterName = configuredClusterName };
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.commits.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);

		// MyCluster was being polled, then its server went down
		Dictionary<string, PerforceServiceCache.ClusterTicker> clusterToTicker = new(StringComparer.OrdinalIgnoreCase)
		{
			["MyCluster"] = new PerforceServiceCache.ClusterTicker("MyCluster", [CreateStreamInfo(streamConfig)])
		};
		cache.Metrics.ClusterPolled("MyCluster", Clock.UtcNow);
		cache.ConnectError = new PerforceException("Connect to server failed; check $P4PORT.");

		await cache.UpdateClusterTickersAsync(clusterToTicker, CancellationToken.None);

		// MyCluster has no resolved streams in either case, so its ticker was stopped
		Assert.AreEqual(0, clusterToTicker.Count);
		recorder.RecordObservableInstruments();
		Assert.AreEqual(expectReported, recorder.Get("horde.commits.last_poll_timestamp").Any(x => x.GetTag("cluster") == "MyCluster"));
	}

	[TestMethod]
	public async Task ClusterWithNoHealthyServerIsReportedAsUnavailableAsync()
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.perforce.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);

		// The server failed its health check, so the load balancer marked it unhealthy
		loadBalancer._p4InfoProbeOverride = (_, _) => Task.FromResult(new PerforceLoadBalancer.ServerHealth(PerforceServerStatus.Unhealthy, "Server failed \"p4 info\" query"));
		await loadBalancer.UpdateHealthTestOnlyAsync(streamConfig.ClusterName, "localhost:1666", null, CancellationToken.None);

		await Assert.ThrowsAsync<PerforceServiceException>(() => cache.UpdateClusterInternalAsync(streamConfig.ClusterName, [CreateStreamInfo(streamConfig)], null, CancellationToken.None));

		// No connection was attempted, so no failure to connect was recorded: the unavailable cluster is what reports the outage
		Assert.AreEqual(0, cache.ConnectedServers.Count);
		Assert.AreEqual(0, recorder.Get("horde.perforce.command.duration").Count);
		Assert.AreEqual("MyCluster", recorder.Get("horde.perforce.cluster.unavailable").Single().GetTag("cluster"));
	}

	[TestMethod]
	public async Task CommandsAreTaggedWithTheConfiguredServerWhenItsNameIsResolvedAsync()
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig, resolveDns: true);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.perforce.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		loadBalancer._dnsResolveOverride = (_, _) => Task.FromResult(new[] { IPAddress.Parse("10.1.2.3") });
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);
		await UserCollection.FindOrAddUserByLoginAsync("dev.user");

		// Nothing is cached for the stream yet, so finding its commits queries the server on a connection with a stream client,
		// which is created through a connection to the cluster
		int numCommits = 0;
		await foreach (ICommit commit in cache.GetCommits(streamConfig).FindAsync(maxResults: 1))
		{
			numCommits++;
		}
		Assert.AreNotEqual(0, numCommits);

		// Both connections were opened to the address the server's name resolved to, but are tagged with the configured server,
		// so the series do not change as the name resolves to other addresses
		CollectionAssert.AreEqual(new[] { "10.1.2.3:1666", "10.1.2.3:1666" }, cache.ConnectedServers);
		IReadOnlyList<RecordedMeasurement> commands = recorder.Get("horde.perforce.command.duration");
		CollectionAssert.IsSubsetOf(new[] { PerforceMetrics.ConnectCommand, "client", "changes" }, commands.Select(x => x.GetTag("command")).ToArray());

		recorder.RecordObservableInstruments();
		IEnumerable<RecordedMeasurement> measurements = commands.Concat(recorder.Get("horde.perforce.connections.in_use")).Concat(recorder.Get("horde.perforce.connections.idle"));
		Assert.IsTrue(measurements.All(x => x.GetTag("server") == "localhost:1666"));
	}

	[TestMethod]
	public async Task CommandsOnAnEdgeServerAreTaggedWithItsAddressAsync()
	{
		StreamConfig streamConfig = CreateStreamConfig();
		BuildConfig buildConfig = CreateBuildConfig(streamConfig);
		using Meter meter = new Meter("PerforceServiceCacheMetricsTests");
		using MetricRecorder recorder = new MetricRecorder(meter, "horde.perforce.");
		await using PerforceLoadBalancer loadBalancer = CreateLoadBalancer(buildConfig);
		await using TestPerforceServiceCache cache = CreateCache(loadBalancer, buildConfig, meter);

		// The workspace of shelved change 12 is bound to an edge server, so deleting the change connects to that server as its owner
		cache.Server.EdgeServerAddress = "edge:1666";
		await cache.DeleteShelvedChangeAsync(streamConfig.ClusterName, 12, CancellationToken.None);

		// The edge server's address comes from its server spec rather than from DNS resolution, so it tags the commands issued on it
		CollectionAssert.AreEqual(new[] { "localhost:1666", "edge:1666" }, cache.ConnectedServers);
		string[] expectedCommands =
		[
			"connect localhost:1666", "change localhost:1666", "client localhost:1666", "server localhost:1666",
			"connect edge:1666", "shelve edge:1666", "change edge:1666"
		];
		CollectionAssert.AreEquivalent(expectedCommands, recorder.Get("horde.perforce.command.duration").Select(x => $"{x.GetTag("command")} {x.GetTag("server")}").ToArray());
	}
}
