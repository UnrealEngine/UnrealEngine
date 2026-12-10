// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.Controllers;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Jupiter.Tests.Functional;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Hosting.Server;
using Microsoft.AspNetCore.Hosting.Server.Features;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.FunctionalTests.Replication;

[TestClass]
public class BlobReplicationIdleTimeoutTests : FunctionalTestBase
{
	private static readonly TimeSpan Deadline = TimeSpan.FromSeconds(15);
	private static readonly NamespaceId Namespace = new("idle-tests");
	private static readonly byte[] Payload = { 1, 2, 3, 4 };
	private static readonly BlobId Blob = BlobId.FromBlob(Payload);

	[TestMethod]
	[DataRow("headers", false)]
	[DataRow("headers", true)]
	[DataRow("full", false)]
	[DataRow("full", true)]
	[DataRow("fallback200", false)]
	[DataRow("fallback200", true)]
	[DataRow("first206", false)]
	[DataRow("first206", true)]
	[DataRow("later206", false)]
	[DataRow("later206", true)]
	[DataRow("fallback416", false)]
	[DataRow("fallback416", true)]
	public async Task EveryDownloadBranchTimesOutWithoutPublishingOrLeakingAsync(string branch, bool filesystem)
	{
		await using StalledStream stalled = new(sendPrefix: branch != "headers");
		using CallbackHandler handler = new((request, _) =>
		{
			long from = request.Headers.Range?.Ranges.Single().From ?? 0;
			const int ChunkSize = 32 * 1024 * 1024;
			if (branch == "fallback416" && request.Headers.Range != null)
			{
				return Task.FromResult(new HttpResponseMessage(HttpStatusCode.RequestedRangeNotSatisfiable));
			}
			if (branch == "later206" && from == 0)
			{
				HttpResponseMessage first = Body(new MemoryStream(new byte[ChunkSize]), ChunkSize, HttpStatusCode.PartialContent);
				first.Content.Headers.ContentRange = new ContentRangeHeaderValue(0, ChunkSize - 1, ChunkSize + Payload.Length);
				return Task.FromResult(first);
			}
			HttpResponseMessage response = Body(stalled, Payload.Length, branch is "first206" or "later206" ? HttpStatusCode.PartialContent : HttpStatusCode.OK);
			if (response.StatusCode == HttpStatusCode.PartialContent)
			{
				response.Content.Headers.ContentRange = new ContentRangeHeaderValue(from, from + Payload.Length - 1, from + Payload.Length);
			}
			return Task.FromResult(response);
		});
		await using Fixture fixture = new(handler, filesystem, branch is not ("full" or "headers"));
		await fixture.InitializeAsync();
		await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => fixture.Replicator.TriggerNewReplicationsAsync().WaitAsync(Deadline));
		Assert.IsTrue(stalled.Settled);
		Assert.IsTrue(stalled.Disposed);
		Assert.AreEqual(1L, fixture.TimeoutCount);
		Assert.AreEqual(0, fixture.Uploads);
		Assert.HasCount(0, await fixture.Log.GetNamespacesAsync().ToListAsync());
		Assert.AreEqual(fixture.CompletedBucket, (await fixture.Store.ReadAsync(fixture.Key))!.LastBucket);
		Assert.HasCount(0, Directory.GetFiles(fixture.Root));
	}

	[TestMethod]
	public async Task ShutdownCancelsPendingBodyWithoutReportingIdleTimeoutAsync()
	{
		await using StalledStream stalled = new();
		using CallbackHandler handler = new((_, _) => Task.FromResult(Body(stalled, Payload.Length)));
		await using Fixture fixture = new(handler, filesystem: true, idleTimeout: TimeSpan.FromSeconds(30));
		await fixture.InitializeAsync();
		Task<bool> run = fixture.Replicator.TriggerNewReplicationsAsync();
		await stalled.Entered.Task.WaitAsync(Deadline);
		await fixture.Replicator.StopReplicatingAsync().WaitAsync(Deadline);
		await Assert.ThrowsAsync<OperationCanceledException>(() => run);
		Assert.AreEqual(0L, fixture.TimeoutCount);
		Assert.AreEqual(0, fixture.Uploads);
		Assert.IsTrue(stalled.Settled);
		Assert.HasCount(0, Directory.GetFiles(fixture.Root));
	}

	[TestMethod]
	public async Task SchedulerWaitsForNoncooperativeSiblingBeforeRetryingAsync()
	{
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource fail = new(TaskCreationOptions.RunContinuationsAsynchronously);
		await using StalledStream stalled = new(fail.Task);
		await using StalledStream noncooperative = new(release.Task);
		int requests = 0;
		bool healthy = false;
		using CallbackHandler handler = new((_, _) => Task.FromResult(healthy
			? Body(new MemoryStream(Payload), Payload.Length)
			: Body(Interlocked.Increment(ref requests) == 1 ? stalled : noncooperative, Payload.Length)));
		await using Fixture fixture = new(handler, filesystem: true, idleTimeout: TimeSpan.FromHours(1), eventBlobs: new[] { Blob, Blob });
		await fixture.InitializeAsync();
		await using ReplicationService scheduler = fixture.CreateScheduler(out Mock<IReplicator> worker);
		try
		{
			await scheduler.OnPollAsync(scheduler.State, CancellationToken.None);
			await Task.WhenAll(stalled.Entered.Task, noncooperative.Entered.Task).WaitAsync(Deadline);
			fail.SetException(new BlobReadIdleTimeoutException(TimeSpan.FromSeconds(1), 1));
			await noncooperative.Canceled.Task.WaitAsync(Deadline);
			Assert.IsFalse(fixture.LastRun!.IsCompleted);
			Assert.IsFalse(noncooperative.Disposed);
			Assert.IsTrue(Directory.GetFiles(fixture.Root).Length > 0);
			await scheduler.OnPollAsync(scheduler.State, CancellationToken.None);
			worker.Verify(value => value.TriggerNewReplicationsAsync(), Times.Once);
			Assert.AreEqual(fixture.CompletedBucket, (await fixture.Store.ReadAsync(fixture.Key))!.LastBucket);
		}
		finally
		{
			fail.TrySetException(new BlobReadIdleTimeoutException(TimeSpan.FromSeconds(1), 1));
			release.TrySetResult();
			if (fixture.LastRun != null)
			{
				await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => fixture.LastRun.WaitAsync(Deadline));
			}
		}
		Assert.IsTrue(noncooperative.Settled);
		Assert.IsTrue(noncooperative.Disposed);
		Assert.AreEqual(0, fixture.Uploads);
		Assert.HasCount(0, Directory.GetFiles(fixture.Root));
		healthy = true;
		await scheduler.OnPollAsync(scheduler.State, CancellationToken.None);
		worker.Verify(value => value.TriggerNewReplicationsAsync(), Times.Once);
		await scheduler.OnPollAsync(scheduler.State, CancellationToken.None);
		await fixture.LastRun!.WaitAsync(Deadline);
		worker.Verify(value => value.TriggerNewReplicationsAsync(), Times.Exactly(2));
		Assert.AreEqual(2, fixture.Uploads);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task SkipRequiresBothExistingPolicyAndRootCopyAsync(bool exists, bool rootExists)
	{
		using CallbackHandler handler = new((_, _) => Task.FromResult(Body(new MemoryStream(Payload), Payload.Length)));
		await using Fixture fixture = new(handler);
		fixture.Blobs.Setup(value => value.ExistsAsync(Namespace, Blob, null, true, It.IsAny<CancellationToken>())).ReturnsAsync(exists);
		fixture.Blobs.Setup(value => value.ExistsInRootStoreAsync(Namespace, Blob, It.IsAny<CancellationToken>())).ReturnsAsync(rootExists);
		await fixture.InitializeAsync();
		await fixture.Replicator.TriggerNewReplicationsAsync().WaitAsync(Deadline);
		Assert.AreEqual(exists && rootExists ? 0 : 1, fixture.Uploads);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RetryCompletesRootWriteAfterSiblingTimeoutAsync(bool useBlobIndex)
	{
		byte[] otherPayload = { 5, 6, 7, 8 };
		BlobId otherBlob = BlobId.FromBlob(otherPayload);
		MemoryBlobStore cache = new();
		MemoryBlobStore root = new();
		ConcurrentDictionary<BlobId, bool> indexed = new();
		Mock<IBlobIndex> index = new();
		index.Setup(value => value.BlobExistsInRegionAsync(Namespace, It.IsAny<BlobId>(), null, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId _, BlobId blob, string? _, CancellationToken _) => Task.FromResult(indexed.ContainsKey(blob)));
		index.Setup(value => value.AddBlobToIndexAsync(Namespace, It.IsAny<BlobId>(), It.IsAny<ulong>(), null, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId _, BlobId blob, ulong _, string? _, CancellationToken _) =>
			{
				indexed.TryAdd(blob, true);
				return Task.CompletedTask;
			});
		TaskCompletionSource writingRoot = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource failDownload = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource releaseWrite = new(TaskCreationOptions.RunContinuationsAsynchronously);
		bool retry = false;
		Mock<IBlobStore> rootStore = new();
		rootStore.Setup(value => value.ExistsAsync(Namespace, It.IsAny<BlobId>(), It.IsAny<bool>(), It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, BlobId blob, bool forceCheck, CancellationToken token) => root.ExistsAsync(ns, blob, forceCheck, token));
		rootStore.Setup(value => value.PutObjectAsync(Namespace, It.IsAny<Stream>(), It.IsAny<BlobId>(), It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, Stream content, BlobId blob, CancellationToken token) =>
			{
				if (!retry)
				{
					Assert.AreEqual(Blob, blob);
					Assert.IsTrue(await cache.ExistsAsync(ns, blob, cancellationToken: token));
					writingRoot.TrySetResult();
					await releaseWrite.Task.WaitAsync(token);
				}
				return await root.PutObjectAsync(ns, content, blob, token);
			});
		await using StalledStream stalled = new(failDownload.Task, sendPrefix: false);
		using CallbackHandler handler = new((request, _) => Task.FromResult(request.RequestUri!.AbsolutePath.EndsWith('/' + Blob.ToString(), StringComparison.Ordinal)
			? Body(new MemoryStream(Payload), Payload.Length)
			: retry ? Body(new MemoryStream(otherPayload), otherPayload.Length) : Body(stalled, otherPayload.Length)));
		Mock<IServiceProvider> provider = new();
		provider.Setup(value => value.GetService(typeof(MemoryBlobStore))).Returns(cache);
		Mock<INamespacePolicyResolver> policies = new();
		policies.Setup(value => value.GetPoliciesForNs(Namespace)).Returns(new NamespacePolicy { UseBlobIndexForExists = useBlobIndex });
		await using Fixture fixture = new(handler, filesystem: true, idleTimeout: TimeSpan.FromHours(1), eventBlobs: new[] { Blob, otherBlob },
			blobServiceFactory: (buffers, log) => new BlobService(provider.Object, Options(new UnrealCloudDDCSettings()), Options(new JupiterSettings()),
				index.Object, log, Mock.Of<IPeerStatusService>(), Mock.Of<IHttpClientFactory>(), Mock.Of<IServiceCredentials>(), policies.Object,
				Mock.Of<IHttpContextAccessor>(), new RequestTiming(), null, TracerProvider.Default.GetTracer("IdleReplicationStorageTests"), buffers, NullLogger<BlobService>.Instance, null)
			{
				BlobStore = new List<IBlobStore> { cache, rootStore.Object },
			});
		await fixture.InitializeAsync();
		Task<bool> run = fixture.Replicator.TriggerNewReplicationsAsync();
		try
		{
			await Task.WhenAll(writingRoot.Task, stalled.Entered.Task).WaitAsync(Deadline);
			failDownload.SetException(new BlobReadIdleTimeoutException(TimeSpan.FromSeconds(1), 0));
			await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => run.WaitAsync(Deadline));
			Assert.IsTrue(await cache.ExistsAsync(Namespace, Blob));
			Assert.IsFalse(await root.ExistsAsync(Namespace, Blob));
			Assert.IsFalse(indexed.ContainsKey(Blob));
			Assert.AreEqual(fixture.CompletedBucket, (await fixture.Store.ReadAsync(fixture.Key))!.LastBucket);
			retry = true;
			run = fixture.Replicator.TriggerNewReplicationsAsync();
			await run.WaitAsync(Deadline);
			foreach (BlobId blob in new[] { Blob, otherBlob })
			{
				await using BlobContents contents = await root.GetObjectAsync(Namespace, blob);
				CollectionAssert.AreEqual(blob == Blob ? Payload : otherPayload, await contents.Stream.ReadAllBytesAsync());
				Assert.IsTrue(indexed.ContainsKey(blob));
			}
			Assert.IsTrue((await fixture.Store.ReadAsync(fixture.Key))!.LastBucket!.FromReplicationBucketIdentifier() >= fixture.FailedBucket.FromReplicationBucketIdentifier());
			Assert.HasCount(0, Directory.GetFiles(fixture.Root));
		}
		finally
		{
			failDownload.TrySetException(new BlobReadIdleTimeoutException(TimeSpan.FromSeconds(1), 0));
			releaseWrite.TrySetResult();
			try
			{
				await run.WaitAsync(Deadline);
			}
			catch when (run.IsCompleted)
			{
			}
		}
	}

	[TestMethod]
	public async Task RealHttpIdleReadReleasesConnectionAndSchedulerRetriesSameWorkerAsync()
	{
		int attempts = 0;
		TaskCompletionSource disconnected = new(TaskCreationOptions.RunContinuationsAsynchronously);
		Fixture? active = null;
		IHost source = TrackHost(new HostBuilder().ConfigureWebHost(web => web.UseKestrel(options => options.Listen(IPAddress.Loopback, 0)).Configure(app => app.Run(async context =>
		{
			if (context.Request.Path.StartsWithSegments("/api/v1/replication-log", StringComparison.Ordinal))
			{
				await context.Response.WriteAsync(active!.LogBody(context.Request.Path.Value!), context.RequestAborted);
				return;
			}
			context.Response.ContentLength = Payload.Length;
			if (Interlocked.Increment(ref attempts) == 1)
			{
				await context.Response.Body.WriteAsync(Payload.AsMemory(0, 1), context.RequestAborted);
				await context.Response.Body.FlushAsync(context.RequestAborted);
				try
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, context.RequestAborted);
				}
				catch (OperationCanceledException) when (context.RequestAborted.IsCancellationRequested)
				{
					disconnected.TrySetResult();
				}
				return;
			}
			await context.Response.Body.WriteAsync(Payload, context.RequestAborted);
		}))).Build());
		await source.StartAsync();
		string address = source.Services.GetRequiredService<IServer>().Features.Get<IServerAddressesFeature>()!.Addresses.Single();
		using SocketsHttpHandler handler = new() { UseProxy = false };
		await using Fixture fixture = new(handler, filesystem: true, source: address, routeLogs: false);
		active = fixture;
		await fixture.InitializeAsync();
		await using ReplicationService scheduler = fixture.CreateScheduler(out Mock<IReplicator> worker);
		await scheduler.OnPollAsync(scheduler.State, CancellationToken.None);
		await Assert.ThrowsExactlyAsync<BlobReadIdleTimeoutException>(() => fixture.LastRun!.WaitAsync(Deadline));
		await disconnected.Task.WaitAsync(Deadline);
		Assert.AreEqual(fixture.CompletedBucket, (await fixture.Store.ReadAsync(fixture.Key))!.LastBucket);
		Assert.AreEqual(0, fixture.Uploads);
		Assert.HasCount(0, Directory.GetFiles(fixture.Root));
		await scheduler.OnPollAsync(scheduler.State, CancellationToken.None);
		worker.Verify(value => value.TriggerNewReplicationsAsync(), Times.Once);
		await scheduler.OnPollAsync(scheduler.State, CancellationToken.None);
		await fixture.LastRun!.WaitAsync(Deadline);
		worker.Verify(value => value.TriggerNewReplicationsAsync(), Times.Exactly(2));
		Assert.AreEqual(2, attempts);
		Assert.AreEqual(1, fixture.Uploads);
		Assert.AreEqual(1L, fixture.TimeoutCount);
		Assert.IsTrue((await fixture.Store.ReadAsync(fixture.Key))!.LastBucket!.FromReplicationBucketIdentifier() >= fixture.FailedBucket.FromReplicationBucketIdentifier());
		Assert.HasCount(1, await fixture.Log.GetNamespacesAsync().ToListAsync());
		Assert.HasCount(0, Directory.GetFiles(fixture.Root));
	}

	private static HttpResponseMessage Body(Stream stream, long length, HttpStatusCode status = HttpStatusCode.OK)
	{
		HttpResponseMessage response = new(status) { Content = new StreamContent(stream) };
		response.Content.Headers.ContentLength = length;
		return response;
	}

	private sealed class Fixture : IAsyncDisposable
	{
		private readonly ServiceProvider _provider;
		private readonly Meter _meter = new("idle-replication-" + Guid.NewGuid().ToString("N"));
		private readonly MeterListener _listener = new();
		private readonly CallbackHandler _router;
		private readonly RoutingHandler _httpHandler;
		private long _timeoutCount;
		private int _uploads;
		private readonly IReadOnlyList<BlobId> _eventBlobs;
		public Mock<IBlobService> Blobs { get; } = new();
		public string Root { get; } = Path.Combine(Path.GetTempPath(), "idle-replication-" + Guid.NewGuid().ToString("N"));
		public MemoryReplicationLog Log { get; } = new();
		public ReplicatorStateStore Store { get; }
		public BlobsReplicator Replicator { get; }
		public ReplicationStateKey Key { get; }
		public int Uploads => Volatile.Read(ref _uploads);
		public long TimeoutCount => Interlocked.Read(ref _timeoutCount);
		public Task<bool>? LastRun { get; private set; }
		private string InitialBucket { get; } = DateTime.UtcNow.AddMinutes(-30).ToReplicationBucket().ToReplicationBucketIdentifier();
		public string CompletedBucket => InitialBucket.FromReplicationBucketIdentifier().AddMinutes(5).ToReplicationBucketIdentifier();
		public string FailedBucket => InitialBucket.FromReplicationBucketIdentifier().AddMinutes(10).ToReplicationBucketIdentifier();

		public Fixture(HttpMessageHandler handler, bool filesystem = false, bool multipart = false, TimeSpan? idleTimeout = null, string source = "http://localhost", bool routeLogs = true, IReadOnlyList<BlobId>? eventBlobs = null, Func<BufferedPayloadFactory, IReplicationLog, IBlobService>? blobServiceFactory = null)
		{
			_eventBlobs = eventBlobs ?? new[] { Blob };
			_provider = new ServiceCollection().AddSingleton<IReplicationLog>(Log).BuildServiceProvider();
			Store = new(_provider, Options(new DataStoreSettings { Enabled = false }), Options(new UnrealCloudDDCSettings()));
			Key = new(Namespace, "idle-replicator", ReplicatorVersion.Blobs, new Uri(source).AbsoluteUri);
			_listener.InstrumentPublished = (instrument, listener) =>
			{
				if (instrument.Meter == _meter && instrument.Name == "blob-replication.download-idle-timeouts")
				{
					listener.EnableMeasurementEvents(instrument);
				}
			};
			_listener.SetMeasurementEventCallback<long>((_, measurement, _, _) => Interlocked.Add(ref _timeoutCount, measurement));
			_listener.Start();
			Tracer tracer = TracerProvider.Default.GetTracer("IdleReplicationTests");
			BufferedPayloadFactory buffers = new(Options(new BufferedPayloadOptions { FilesystemTempPayloadRoot = Root, MemoryBufferSize = filesystem ? 0 : int.MaxValue }), tracer, NullLogger<BufferedPayloadFactory>.Instance, _meter);
			Blobs.Setup(value => value.PutObjectAsync(It.IsAny<NamespaceId>(), It.IsAny<IBufferedPayload>(), It.IsAny<BlobId>(), It.IsAny<BucketId?>(), It.IsAny<bool?>(), It.IsAny<CancellationToken>()))
				.Returns(async (NamespaceId ns, IBufferedPayload payload, BlobId blob, BucketId? bucket, bool? bypass, CancellationToken token) =>
				{
					await using Stream stream = payload.GetStream();
					Assert.AreEqual(blob, BlobId.FromBlob(await stream.ReadAllBytesAsync(token)));
					Interlocked.Increment(ref _uploads);
					return blob;
				});
			_router = new((request, _) => Task.FromResult(new HttpResponseMessage(HttpStatusCode.OK) { Content = new StringContent(LogBody(request.RequestUri!.AbsolutePath)) }));
			_httpHandler = new(handler, routeLogs ? _router : null);
			Replicator = new(new ReplicatorSettings
			{
				Version = ReplicatorVersion.Blobs, ReplicatorName = Key.Name, NamespaceToReplicate = Namespace.ToString(), ConnectionString = source,
				EnableMultipartReplications = multipart, BlobReadIdleTimeout = idleTimeout ?? TimeSpan.FromMilliseconds(250), MaxParallelReplications = 2,
			}, new ClusterSettings(), blobServiceFactory?.Invoke(buffers, Log) ?? Blobs.Object, new ClientFactory(_httpHandler), Log, Mock.Of<IServiceCredentials>(), tracer, buffers, NullLogger<BlobsReplicator>.Instance, _meter, Store);
		}

		public Task<bool> InitializeAsync() => Store.WriteAsync(Key, InitialBucket);

		public string LogBody(string path) => JsonSerializer.Serialize(new BlobReplicationLogEvents(path.EndsWith('/' + FailedBucket, StringComparison.Ordinal)
			? _eventBlobs.Select(blob => new BlobReplicationLogEvent(Namespace, blob, Guid.NewGuid(), FailedBucket, FailedBucket.FromReplicationBucketIdentifier(), BlobReplicationLogEvent.OpType.Added, null)).ToList()
			: new List<BlobReplicationLogEvent>()));

		public ReplicationService CreateScheduler(out Mock<IReplicator> worker)
		{
			ReplicationService scheduler = new(Options(new ReplicationSettings { Enabled = true }), Options(new ClusterSettings()), _provider,
				Mock.Of<ILeaderElection>(leader => leader.IsThisInstanceLeader()), NullLogger<ReplicationService>.Instance);
			worker = new();
			worker.SetupGet(value => value.Info).Returns(Replicator.Info);
			worker.Setup(value => value.TriggerNewReplicationsAsync()).Returns(() => LastRun = Replicator.TriggerNewReplicationsAsync());
			worker.Setup(value => value.StopReplicatingAsync()).Returns(Replicator.StopReplicatingAsync);
			scheduler.State.Replicators.Add(worker.Object);
			return scheduler;
		}

		public async ValueTask DisposeAsync()
		{
			await Replicator.StopReplicatingAsync().WaitAsync(Deadline);
			Replicator.Dispose();
			Store.Dispose();
			_httpHandler.Dispose();
			_router.Dispose();
			_listener.Dispose();
			_meter.Dispose();
			await _provider.DisposeAsync();
			Directory.Delete(Root, true);
		}
	}

	private static IOptionsMonitor<T> Options<T>(T value) where T : class => Mock.Of<IOptionsMonitor<T>>(options => options.CurrentValue == value);

	private sealed class ClientFactory : IHttpClientFactory
	{
		private readonly HttpMessageHandler _handler;
		public ClientFactory(HttpMessageHandler handler) => _handler = handler;
		public HttpClient CreateClient(string name) => new(_handler, disposeHandler: false);
	}

	private sealed class RoutingHandler : HttpMessageHandler
	{
		private readonly HttpMessageInvoker _blobs;
		private readonly HttpMessageInvoker? _logs;
		public RoutingHandler(HttpMessageHandler handler, HttpMessageHandler? logHandler)
		{
			_blobs = new(handler, disposeHandler: false);
			_logs = logHandler == null ? null : new(logHandler, disposeHandler: false);
		}
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken)
			=> (_logs != null && request.RequestUri!.AbsolutePath.StartsWith("/api/v1/replication-log", StringComparison.Ordinal) ? _logs : _blobs).SendAsync(request, cancellationToken);
		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				_blobs.Dispose();
				_logs?.Dispose();
			}
			base.Dispose(disposing);
		}
	}

	private sealed class CallbackHandler : HttpMessageHandler
	{
		private readonly Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> _callback;
		public CallbackHandler(Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> callback) => _callback = callback;
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => _callback(request, cancellationToken);
	}

	private sealed class StalledStream : StreamWrapper
	{
		private readonly Task? _release;
		private bool _sentPrefix;
		public StalledStream(Task? release = null, bool sendPrefix = true) : base(Stream.Null)
		{
			_release = release;
			_sentPrefix = !sendPrefix;
		}
		public TaskCompletionSource Entered { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		public TaskCompletionSource Canceled { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		public bool Settled { get; private set; }
		public bool Disposed { get; private set; }
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			if (!_sentPrefix)
			{
				_sentPrefix = true;
				buffer.Span[0] = Payload[0];
				return 1;
			}
			Entered.TrySetResult();
			try
			{
				await using CancellationTokenRegistration registration = cancellationToken.Register(() => Canceled.TrySetResult());
				if (_release != null)
				{
					await _release;
				}
				else
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				}
				return 0;
			}
			finally
			{
				Settled = true;
			}
		}
		public override void Close()
		{
			Disposed = true;
			base.Close();
		}
	}
}
