// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Net;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Amazon.S3;
using Amazon.S3.Model;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class S3DataStoreStartupTests
{
	private static readonly KeyspaceId s_keyspace = KeyspaceId.FromStoragePool(string.Empty);

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task StartupRetriesOnlyTheFailedPageBeforeBecomingReadyAsync(bool laterPage)
	{
		await using Fixture fixture = new();
		List<string> tokens = new();
		bool failed = false;
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
			.ReturnsAsync((ListObjectsV2Request request, CancellationToken _) =>
			{
				tokens.Add(request.ContinuationToken ?? "first");
				if (!failed && laterPage == (request.ContinuationToken != null))
				{
					failed = true;
					throw DataStoreS3RetryTests.Throttle();
				}
				return Page(request, request.ContinuationToken == null ? fixture.First : fixture.Second, request.ContinuationToken == null);
			});
		Task startup = fixture.Host.StartAsync();
		await fixture.Clock.BackoffScheduled.Task.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.IsFalse(fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().ApplicationStarted.IsCancellationRequested);
		fixture.Clock.Advance(TimeSpan.FromSeconds(5));
		await startup.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.IsTrue(fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().ApplicationStarted.IsCancellationRequested);
		CollectionAssert.AreEqual(laterPage ? new[] { "first", "page2", "page2" } : new[] { "first", "first", "page2" }, tokens);
		Assert.AreEqual(2, fixture.GetCount);
		string directory = ((FilesystemDataStoreTableLog)fixture.Logs.GetLogFor(s_keyspace, TableType.Ref, "p0")).GetStateDirectory().FullName;
		CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, await File.ReadAllBytesAsync(Path.Combine(directory, fixture.First)));
		CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, await File.ReadAllBytesAsync(Path.Combine(directory, fixture.Second)));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task StartupCancellationReachesS3AndNeverSignalsReadyAsync(bool applicationStopping)
	{
		await using Fixture fixture = new();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		CancellationToken observed = default;
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
			.Returns(async (ListObjectsV2Request _, CancellationToken token) =>
			{
				observed = token;
				entered.SetResult();
				await Task.Delay(Timeout.InfiniteTimeSpan, token).WaitAsync(TimeSpan.FromSeconds(10), CancellationToken.None);
				return new ListObjectsV2Response();
			});
		using CancellationTokenSource cancellation = new();
		Task startup = fixture.Host.StartAsync(cancellation.Token);
		await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
		if (applicationStopping)
		{
			fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().StopApplication();
		}
		else
		{
			await cancellation.CancelAsync();
		}
		await Assert.ThrowsAsync<OperationCanceledException>(() => startup.WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.IsTrue(observed.IsCancellationRequested);
		Assert.IsFalse(fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().ApplicationStarted.IsCancellationRequested);
	}

	[TestMethod]
	public async Task PermanentStartupFailureNeverSignalsReadyAsync()
	{
		await using Fixture fixture = new();
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
			.ThrowsAsync(new AmazonS3Exception("Access denied") { ErrorCode = "AccessDenied", StatusCode = HttpStatusCode.Forbidden });
		await Assert.ThrowsExactlyAsync<AmazonS3Exception>(() => fixture.Host.StartAsync());
		fixture.Client.Verify(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()), Times.Once);
		Assert.IsFalse(fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().ApplicationStarted.IsCancellationRequested);
	}

	[TestMethod]
	[DataRow(false, HttpStatusCode.ServiceUnavailable)]
	[DataRow(true, HttpStatusCode.ServiceUnavailable)]
	[DataRow(false, HttpStatusCode.TooManyRequests)]
	[DataRow(true, HttpStatusCode.TooManyRequests)]
	public async Task SustainedStartupThrottlingRetriesUntilCancellationWhileRuntimeReadsStayBoundedAsync(bool download, HttpStatusCode status)
	{
		await using Fixture fixture = new();
		AmazonS3Exception throttle = new("Throttled") { StatusCode = status, ErrorCode = status == HttpStatusCode.TooManyRequests ? "TooManyRequests" : "SlowDown" };
		int startupCalls = 0;
		if (download)
		{
			fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync((ListObjectsV2Request request, CancellationToken _) => Page(request, fixture.First, more: false));
			fixture.Client.Setup(client => client.GetObjectAsync(It.IsAny<string>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync(() =>
				{
					Interlocked.Increment(ref startupCalls);
					throw throttle;
				});
		}
		else
		{
			fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync(() =>
				{
					Interlocked.Increment(ref startupCalls);
					throw throttle;
				});
		}
		using CancellationTokenSource cancellation = new();
		Task startup = fixture.Host.StartAsync(cancellation.Token);
		for (int attempt = 0; attempt < 3; attempt++)
		{
			await fixture.Clock.WaitForBackoffAsync();
			fixture.Clock.Advance(TimeSpan.FromSeconds(30));
		}
		await fixture.Clock.WaitForBackoffAsync();
		Assert.AreEqual(4, startupCalls);
		Assert.IsFalse(startup.IsCompleted, "Startup must survive both the runtime attempt limit and 60 seconds of elapsed time.");
		Assert.IsFalse(fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().ApplicationStarted.IsCancellationRequested);

		fixture.Client.Setup(client => client.GetObjectAsync(It.IsAny<string>(), "event.bulk", It.IsAny<CancellationToken>()))
			.ThrowsAsync(throttle);
		FileInfo destination = new(Path.Combine(fixture.Root, "event.bulk"));
		Task<bool> runtimeRead = fixture.Store.GetFileAsync(s_keyspace, "event.bulk", destination, CancellationToken.None);
		fixture.Clock.Advance(await fixture.Clock.WaitForBackoffAsync());
		await Assert.ThrowsExactlyAsync<AmazonS3Exception>(() => runtimeRead.WaitAsync(TimeSpan.FromSeconds(10)));
		fixture.Client.Verify(client => client.GetObjectAsync(It.IsAny<string>(), "event.bulk", It.IsAny<CancellationToken>()), Times.Exactly(2));
		Assert.IsFalse(startup.IsCompleted);

		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => startup.WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.IsFalse(fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().ApplicationStarted.IsCancellationRequested);
	}

	[TestMethod]
	public async Task RetryLayerPreservesNestedTransferConcurrencyAcrossInstancesAsync()
	{
		const int Prefixes = 4;
		int processors = Environment.ProcessorCount;
		int expectedEachOperation = 2 * Prefixes * processors;
		TaskCompletionSource allEntered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int activeGet = 0;
		int activePut = 0;
		async Task HoldAsync(bool isGet)
		{
			if (isGet)
			{
				Interlocked.Increment(ref activeGet);
			}
			else
			{
				Interlocked.Increment(ref activePut);
			}
			if (Volatile.Read(ref activeGet) == expectedEachOperation && Volatile.Read(ref activePut) == expectedEachOperation)
			{
				allEntered.TrySetResult();
			}
			await release.Task.WaitAsync(TimeSpan.FromSeconds(30));
			if (isGet)
			{
				Interlocked.Decrement(ref activeGet);
			}
			else
			{
				Interlocked.Decrement(ref activePut);
			}
		}
		await using Fixture first = new(Prefixes);
		await using Fixture second = new(Prefixes);
		foreach (Fixture fixture in new[] { first, second })
		{
			fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync((ListObjectsV2Request request, CancellationToken _) => new ListObjectsV2Response
				{
					S3Objects = Enumerable.Range(0, processors).Select(_ => new S3Object { Key = request.Prefix + DataStoreSegmentId.NewId() + ".bulk", Size = 3, LastModified = DateTime.UtcNow }).ToList()
				});
			fixture.Client.Setup(client => client.GetObjectAsync(It.IsAny<string>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.Returns(async () =>
				{
					await HoldAsync(isGet: true);
					return Response();
				});
			fixture.Client.Setup(client => client.PutObjectAsync(It.IsAny<PutObjectRequest>(), It.IsAny<CancellationToken>()))
				.Returns(async () =>
				{
					await HoldAsync(isGet: false);
					return new PutObjectResponse();
				});
			for (int prefix = 0; prefix < Prefixes; prefix++)
			{
				DirectoryInfo directory = ((FilesystemDataStoreTableLog)fixture.Logs.GetLogFor(s_keyspace, TableType.Ref, "p" + prefix)).GetStateDirectory();
				directory.Create();
				for (int file = 0; file < processors; file++)
				{
					await File.WriteAllBytesAsync(Path.Combine(directory.FullName, DataStoreSegmentId.NewId() + ".bulk"), new byte[] { 1, 2, 3 });
				}
			}
		}
		Task work = Task.WhenAll(first.Logs.ReconcilePrefixesAsync(default), second.Logs.ReconcilePrefixesAsync(default));
		try
		{
			await allEntered.Task.WaitAsync(TimeSpan.FromSeconds(30));
			Assert.AreEqual(expectedEachOperation, activeGet);
			Assert.AreEqual(expectedEachOperation, activePut);
		}
		finally
		{
			release.TrySetResult();
			await work.WaitAsync(TimeSpan.FromSeconds(30));
		}
	}

	[TestMethod]
	public async Task PermanentUploadFailureCancelsThrottledDownloadAsync()
	{
		await using Fixture fixture = new();
		AmazonS3Exception failure = new("Access denied") { ErrorCode = "AccessDenied", StatusCode = HttpStatusCode.Forbidden };
		DirectoryInfo directory = ((FilesystemDataStoreTableLog)fixture.Logs.GetLogFor(s_keyspace, TableType.Ref, "p0")).GetStateDirectory();
		directory.Create();
		await File.WriteAllBytesAsync(Path.Combine(directory.FullName, fixture.Second), new byte[] { 4, 5, 6 });
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
			.ReturnsAsync((ListObjectsV2Request request, CancellationToken _) => Page(request, fixture.First, more: false));
		fixture.Client.Setup(client => client.GetObjectAsync(It.IsAny<string>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
			.ThrowsAsync(DataStoreS3RetryTests.Throttle());
		fixture.Client.Setup(client => client.PutObjectAsync(It.IsAny<PutObjectRequest>(), It.IsAny<CancellationToken>()))
			.Returns(async () =>
			{
				await fixture.Clock.BackoffScheduled.Task.WaitAsync(TimeSpan.FromSeconds(10));
				throw failure;
			});

		AmazonS3Exception actual = await Assert.ThrowsExactlyAsync<AmazonS3Exception>(() => fixture.Host.StartAsync().WaitAsync(TimeSpan.FromSeconds(10)));
		Assert.AreSame(failure, actual);
		fixture.Client.Verify(client => client.GetObjectAsync(It.IsAny<string>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Once);
		Assert.IsFalse(fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().ApplicationStarted.IsCancellationRequested);
	}

	[TestMethod]
	public async Task PermanentDownloadFailureCancelsAndJoinsUploadAsync()
	{
		await using Fixture fixture = new();
		AmazonS3Exception failure = new("Access denied") { ErrorCode = "AccessDenied", StatusCode = HttpStatusCode.Forbidden };
		TaskCompletionSource uploading = new(TaskCreationOptions.RunContinuationsAsynchronously);
		bool uploadExited = false;
		DirectoryInfo directory = ((FilesystemDataStoreTableLog)fixture.Logs.GetLogFor(s_keyspace, TableType.Ref, "p0")).GetStateDirectory();
		directory.Create();
		await File.WriteAllBytesAsync(Path.Combine(directory.FullName, fixture.Second), new byte[] { 4, 5, 6 });
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
			.ReturnsAsync((ListObjectsV2Request request, CancellationToken _) => Page(request, fixture.First, more: false));
		fixture.Client.Setup(client => client.PutObjectAsync(It.IsAny<PutObjectRequest>(), It.IsAny<CancellationToken>()))
			.Returns(async (PutObjectRequest _, CancellationToken token) =>
			{
				try
				{
					uploading.TrySetResult();
					await Task.Delay(Timeout.InfiniteTimeSpan, token).WaitAsync(TimeSpan.FromSeconds(10), CancellationToken.None);
					return new PutObjectResponse();
				}
				finally
				{
					uploadExited = true;
				}
			});
		fixture.Client.Setup(client => client.GetObjectAsync(It.IsAny<string>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
			.Returns(async () =>
			{
				await uploading.Task.WaitAsync(TimeSpan.FromSeconds(10));
				throw failure;
			});

		Assert.AreSame(failure, await Assert.ThrowsExactlyAsync<AmazonS3Exception>(() => fixture.Host.StartAsync().WaitAsync(TimeSpan.FromSeconds(10))));
		Assert.IsTrue(uploadExited);
		Assert.IsFalse(fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().ApplicationStarted.IsCancellationRequested);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task ReconciliationExitJoinsStartedHydrationAsync(bool localOnly, bool fail)
	{
		await using Fixture fixture = new(preReady: true);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource enumerating = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using CancellationTokenSource cancellation = new();
		InvalidOperationException failure = new("Enumeration failed");
		CancellationToken hydrationToken = default;
		fixture.Tables.Setup(tables => tables.HydratePrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
			.Returns((TableType _, KeyspaceId _, string _, CancellationToken token) =>
			{
				hydrationToken = token;
				entered.TrySetResult();
				return release.Task.WaitAsync(token);
			});

		async Task EndEnumerationAsync(CancellationToken token)
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10), token);
			enumerating.TrySetResult();
			if (fail)
			{
				throw failure;
			}
			await Task.Delay(Timeout.InfiniteTimeSpan, token).WaitAsync(TimeSpan.FromSeconds(10), CancellationToken.None);
		}

		async IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> PrefixesAsync([EnumeratorCancellation] CancellationToken token)
		{
			if (!localOnly)
			{
				yield return (s_keyspace, "p0");
				await EndEnumerationAsync(token);
			}
		}

		fixture.Objects.Setup(objects => objects.EnumeratePrefixesAsync(It.IsAny<TableType>(), It.IsAny<CancellationToken>()))
			.Returns((TableType _, CancellationToken token) => PrefixesAsync(token));
		int listings = 0;
		fixture.Client.Setup(client => client.ListObjectsV2Async(It.IsAny<ListObjectsV2Request>(), It.IsAny<CancellationToken>()))
			.Returns(async (ListObjectsV2Request _, CancellationToken token) =>
			{
				if (Interlocked.Increment(ref listings) == 2)
				{
					await EndEnumerationAsync(token);
				}
				return new ListObjectsV2Response();
			});
		if (localOnly)
		{
			foreach (string prefix in new[] { "p0", "p1" })
			{
				((FilesystemDataStoreTableLog)fixture.Logs.GetLogFor(s_keyspace, TableType.Ref, prefix)).GetStateDirectory().Create();
			}
		}

		Task startup = fixture.Host.StartAsync(cancellation.Token);
		try
		{
			await enumerating.Task.WaitAsync(TimeSpan.FromSeconds(10));
			if (!fail)
			{
				await cancellation.CancelAsync();
			}
			await Assert.ThrowsExactlyAsync<TimeoutException>(() => startup.WaitAsync(TimeSpan.FromMilliseconds(100)));
			Assert.IsFalse(hydrationToken.CanBeCanceled, "An accepted shared hydration must be joined, not just its caller's cancellable wait.");
			Assert.IsFalse(fixture.Host.Services.GetRequiredService<IHostApplicationLifetime>().ApplicationStarted.IsCancellationRequested);
		}
		finally
		{
			release.TrySetResult();
			if (!fail)
			{
				await cancellation.CancelAsync();
			}
			try
			{
				await startup.WaitAsync(TimeSpan.FromSeconds(10));
			}
			catch (Exception exception) when (exception is OperationCanceledException || ReferenceEquals(exception, failure))
			{
			}
		}
		if (fail)
		{
			Assert.AreSame(failure, await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => startup.WaitAsync(TimeSpan.FromSeconds(10))));
		}
		else
		{
			await Assert.ThrowsAsync<OperationCanceledException>(() => startup.WaitAsync(TimeSpan.FromSeconds(10)));
		}
	}

	[TestMethod]
	public async Task HydrationShutdownJoinsActiveWorkAndCancelsQueuedWorkAsync()
	{
		await using Fixture fixture = new(preReady: true);
		DataStoreSpeculativeHydrationService hydration = fixture.Host.Services.GetRequiredService<DataStoreSpeculativeHydrationService>();
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Tables.Setup(tables => tables.HydratePrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
			.Returns((TableType _, KeyspaceId _, string _, CancellationToken token) =>
			{
				entered.TrySetResult();
				return release.Task.WaitAsync(token);
			});
		Task<bool> active = hydration.HydratePreReadyAsync(TableType.Ref, s_keyspace, "active", default);
		Task<bool> queued = hydration.HydratePreReadyAsync(TableType.Ref, s_keyspace, "queued", default);
		Task stopped = Task.CompletedTask;
		try
		{
			await entered.Task.WaitAsync(TimeSpan.FromSeconds(10));
			stopped = hydration.StopAsync(new CancellationToken(canceled: true));
			Assert.IsFalse(await queued.WaitAsync(TimeSpan.FromSeconds(10)));
			await Assert.ThrowsExactlyAsync<TimeoutException>(() => stopped.WaitAsync(TimeSpan.FromMilliseconds(100)));
			Assert.IsFalse(await hydration.HydratePreReadyAsync(TableType.Ref, s_keyspace, "late", default));
			fixture.Tables.Verify(tables => tables.HydratePrefixAsync(It.IsAny<TableType>(), It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Once);
		}
		finally
		{
			release.TrySetResult();
			await stopped.WaitAsync(TimeSpan.FromSeconds(10));
			await Task.WhenAll(active, queued).WaitAsync(TimeSpan.FromSeconds(10));
		}
		Assert.IsTrue(await active);
	}

	private static ListObjectsV2Response Page(ListObjectsV2Request request, string file, bool more) => new()
	{
		S3Objects = new() { new() { Key = request.Prefix + file, Size = 3, LastModified = DateTime.UtcNow } },
		IsTruncated = more,
		NextContinuationToken = more ? "page2" : null
	};

	private static GetObjectResponse Response() => new() { ResponseStream = new MemoryStream(new byte[] { 1, 2, 3 }), ContentLength = 3, LastModified = DateTime.UtcNow };

	private sealed class Fixture : IAsyncDisposable
	{
		public string Root { get; } = Directory.CreateTempSubdirectory("s3-startup-tests-").FullName;
		public string First { get; } = DataStoreSegmentId.NewId() + ".bulk";
		public string Second { get; } = DataStoreSegmentId.NewId() + ".bulk";
		public Mock<IAmazonS3> Client { get; } = new(MockBehavior.Strict);
		public AmazonS3Store Store { get; }
		public S3RetryTestClock Clock { get; } = new();
		public Mock<IDataStoreObjectStore> Objects { get; } = new();
		public Mock<IDataStoreTableService> Tables { get; } = new();
		public Mock<ILogger<DataStoreTableLogService>> Logger { get; } = new();
		public LocalCloudEventPublisher Events { get; } = new();
		public IHost Host { get; }
		public DataStoreTableLogService Logs { get; }
		public int GetCount;

		public Fixture(int prefixes = 1, bool preReady = false)
		{
			S3Settings settings = new() { BucketName = "repro-bucket", CreateBucketIfMissing = false, SetBucketPolicies = false, UseMultiPartUpload = false };
			IOptionsMonitor<S3Settings> options = Mock.Of<IOptionsMonitor<S3Settings>>(monitor => monitor.CurrentValue == settings);
			JupiterSettings jupiter = new() { CurrentSite = "site" };
			Tracer tracer = TracerProvider.Default.GetTracer(nameof(S3DataStoreStartupTests));
			BufferedPayloadOptions payloadOptions = new() { FilesystemTempPayloadRoot = Root };
			BufferedPayloadFactory payloadFactory = new(Mock.Of<IOptionsMonitor<BufferedPayloadOptions>>(monitor => monitor.CurrentValue == payloadOptions), tracer, NullLogger<BufferedPayloadFactory>.Instance);
			S3StorageBackendFactory factory = new(Client.Object, options, tracer, NullLogger<AmazonStorageBackend>.Instance, payloadFactory);
			Store = new AmazonS3Store(Client.Object, options, Mock.Of<IOptionsMonitor<JupiterSettings>>(monitor => monitor.CurrentValue == jupiter), Mock.Of<INamespacePolicyResolver>(), NullLogger<AmazonS3Store>.Instance, factory, Mock.Of<IServiceProvider>(), Clock);
			Client.Setup(client => client.GetObjectAsync(It.IsAny<string>(), It.IsAny<string>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync(() =>
				{
					Interlocked.Increment(ref GetCount);
					return Response();
				});
			Objects.Setup(objects => objects.EnumeratePrefixesAsync(It.IsAny<TableType>(), It.IsAny<CancellationToken>())).Returns((TableType _, CancellationToken token) => PrefixesAsync(prefixes, token));
			Objects.Setup(objects => objects.EnumerateFilesAsync(It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<CancellationToken>())).Returns((KeyspaceId keyspace, string path, CancellationToken token) => Store.EnumerateFilesAsync(keyspace, path, token));
			Objects.Setup(objects => objects.GetFileAsync(It.IsAny<KeyspaceId>(), It.IsAny<string>(), It.IsAny<FileInfo>(), It.IsAny<CancellationToken>())).Returns((KeyspaceId keyspace, string path, FileInfo destination, CancellationToken token) => Store.GetFileAsync(keyspace, path, destination, token));
			Objects.Setup(objects => objects.PutFileAsync(It.IsAny<KeyspaceId>(), It.IsAny<FileInfo>(), It.IsAny<string>(), It.IsAny<CancellationToken>())).Returns((KeyspaceId keyspace, FileInfo source, string path, CancellationToken token) => Store.PutFileAsync(keyspace, source, path, token));
			Tables.Setup(tables => tables.IsLocal(It.IsAny<TableType>())).Returns(true);
			Tables.Setup(tables => tables.GetLocalTableTypes()).Returns(new[] { TableType.Ref });
			Host = new HostBuilder().ConfigureServices(services =>
			{
				services.AddLogging();
				services.Configure<DataStoreSettings>(data =>
				{
					data.Enabled = true;
					data.RootDir = Root;
					data.MaxParallelReconcileTasks = prefixes;
					data.SpeculativeHydration.Enabled = preReady;
					data.SpeculativeHydration.PreReady.Mode = SpeculativeHydrationMode.All;
					data.SpeculativeHydration.PreReady.MaxConcurrency = 1;
				});
				services.Configure<UnrealCloudDDCSettings>(global => global.DataStoreImplementation = UnrealCloudDDCSettings.DataStoreImplementations.Filesystem);
				services.Configure<Jupiter.GCSettings>(_ => { });
				services.Configure<NamespaceSettings>(_ => { });
				services.AddSingleton(Objects.Object);
				services.AddSingleton<ICloudEventSource>(Events);
				services.AddSingleton(Tables.Object);
				services.AddSingleton(Logger.Object);
				services.AddSingleton(tracer);
				services.AddSingleton<DataStoreSpeculativeHydrationService>();
				services.AddSingleton<DataStoreTableLogService>();
				services.AddHostedService(provider => provider.GetRequiredService<DataStoreTableLogService>());
			}).Build();
			Logs = Host.Services.GetRequiredService<DataStoreTableLogService>();
		}

		private static async IAsyncEnumerable<(KeyspaceId keyspace, string prefix)> PrefixesAsync(int count, [EnumeratorCancellation] CancellationToken cancellationToken)
		{
			await Task.CompletedTask;
			for (int index = 0; index < count; index++)
			{
				cancellationToken.ThrowIfCancellationRequested();
				yield return (s_keyspace, "p" + index);
			}
		}

		public async ValueTask DisposeAsync()
		{
			await Host.StopAsync().WaitAsync(TimeSpan.FromSeconds(10));
			foreach (IDisposable log in Logs.GetAllLogs().Cast<IDisposable>())
			{
				log.Dispose();
			}
			if (Host is IAsyncDisposable disposable)
			{
				await disposable.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(10));
			}
			else
			{
				Host.Dispose();
			}
			Directory.Delete(Root, recursive: true);
		}
	}
}
