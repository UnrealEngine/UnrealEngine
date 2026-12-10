// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Hosting.Server;
using Microsoft.AspNetCore.Hosting.Server.Features;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Http.Features;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;
using DownloadFixture = Jupiter.Tests.Unit.S3MultipartDownloadTests.DownloadFixture;

namespace Jupiter.Tests.Unit;

[TestClass]
public class S3MultipartConsumerTests
{
	private static readonly NamespaceId s_namespace = new NamespaceId("multipart-tests");
	private static readonly BlobId s_blob = new BlobId(new string('1', 40));

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CachePopulationReusesSeekableDownloadAndCleansUpOnFailureAsync(bool failCacheWrite)
	{
		using DownloadFixture fixture = new DownloadFixture();
		Mock<IBlobStore> cache = new Mock<IBlobStore>();
		cache.Setup(store => store.GetObjectAsync(s_namespace, s_blob, It.IsAny<LastAccessTrackingFlags>(), false, It.IsAny<CancellationToken>()))
			.ThrowsAsync(new BlobNotFoundException(s_namespace, s_blob));
		cache.Setup(store => store.PutObjectAsync(s_namespace, It.IsAny<Stream>(), s_blob, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId _, Stream stream, BlobId id, CancellationToken token) =>
			{
				Assert.IsInstanceOfType<PooledDownloadStream>(stream, "Cache population must not rebuffer the download.");
				using MemoryStream destination = new MemoryStream();
				await stream.CopyToAsync(destination, token);
				CollectionAssert.AreEqual(fixture.Expected, destination.ToArray());
				if (failCacheWrite)
				{
					throw new IOException("Cache write failed");
				}
				return id;
			});
		BlobService service = CreateService(fixture, new HttpContextAccessor(), cache.Object);
		if (failCacheWrite)
		{
			await Assert.ThrowsExactlyAsync<IOException>(() => service.GetObjectAsync(s_namespace, s_blob));
		}
		else
		{
			await using BlobContents contents = await service.GetObjectAsync(s_namespace, s_blob);
			Assert.AreEqual(0L, contents.Stream.Position);
			Assert.AreEqual(3, fixture.Pool.Outstanding);
			byte[] bytes = new byte[15];
			await contents.Stream.ReadExactlyAsync(bytes);
			CollectionAssert.AreEqual(fixture.Expected, bytes);
		}
		Assert.AreEqual(0, fixture.Pool.Outstanding);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MultipartVerificationReleasesDownloadOnSuccessAndFailureAsync(bool wrongHash)
	{
		using DownloadFixture fixture = new DownloadFixture();
		Mock<IBlobStore> store = new Mock<IBlobStore>();
		Mock<IMultipartBlobStore> multipart = store.As<IMultipartBlobStore>();
		multipart.Setup(value => value.GetMultipartObjectByNameAsync(s_namespace, "upload", It.IsAny<CancellationToken>()))
			.Returns((NamespaceId _, string _, CancellationToken token) => fixture.Backend.TryReadAsync("upload", cancellationToken: token));
		BlobService service = CreateService(fixture, new HttpContextAccessor());
		service.BlobStore = new[] { store.Object };
		BlobId expectedHash = BlobId.FromBlob(fixture.Expected);
		if (wrongHash)
		{
			await Assert.ThrowsAsync<Exception>(() => service.VerifyMultipartUpload(s_namespace, s_blob, "upload", false));
		}
		else
		{
			(ContentId _, BlobId verifiedHash) = await service.VerifyMultipartUpload(s_namespace, expectedHash, "upload", false);
			Assert.AreEqual(expectedHash, verifiedHash);
		}
		multipart.Verify(value => value.RenameMultipartBlobAsync(s_namespace, "upload", expectedHash, It.IsAny<CancellationToken>()), wrongHash ? Times.Never() : Times.Once());
		Assert.AreEqual(0, fixture.Pool.Outstanding);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task HttpRangeAndEarlyResponseReleaseDownloadAsync(bool discard)
	{
		using DownloadFixture fixture = new DownloadFixture();
		HttpContextAccessor accessor = new HttpContextAccessor();
		BlobService service = CreateService(fixture, accessor);
		TaskCompletionSource completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		using IHost host = new HostBuilder().ConfigureWebHost(web => web.UseTestServer()
			.ConfigureServices(services => services.AddLogging())
			.Configure(app =>
			{
				app.Use((context, next) =>
				{
					// Register before cleanup so this runs after it, in reverse registration order.
					context.Response.OnCompleted(() =>
					{
						completed.SetResult();
						return Task.CompletedTask;
					});
					return next(context);
				});
				app.UseMiddleware<RequestDisposalMiddleware>();
				app.Run(async context =>
				{
					accessor.HttpContext = context;
					BlobContents contents = await service.GetObjectAsync(s_namespace, s_blob);
					if (discard)
					{
						context.Response.StatusCode = StatusCodes.Status415UnsupportedMediaType;
						return;
					}
					await Results.Stream(contents.Stream, "application/octet-stream", enableRangeProcessing: true).ExecuteAsync(context);
				});
			})).Build();
		await host.StartAsync();
		using HttpClient client = host.GetTestClient();
		using HttpRequestMessage request = new HttpRequestMessage(HttpMethod.Get, "/download");
		request.Headers.Range = new RangeHeaderValue(5, 13);
		using HttpResponseMessage response = await client.SendAsync(request);
		Assert.AreEqual(discard ? HttpStatusCode.UnsupportedMediaType : HttpStatusCode.PartialContent, response.StatusCode);
		if (!discard)
		{
			CollectionAssert.AreEqual(fixture.Expected[5..14], await response.Content.ReadAsByteArrayAsync());
		}
		await completed.Task.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.AreEqual(0, fixture.Pool.Outstanding);
		Assert.AreEqual(3, fixture.Pool.Returns);
		await host.StopAsync();
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ParallelBlobReadsUseOneCleanupCallbackOnKestrelAsync(bool failRequest)
	{
		using DownloadFixture fixture = new DownloadFixture();
		HttpContextAccessor accessor = new HttpContextAccessor();
		BlobService service = CreateService(fixture, accessor);
		int disposed = 0;
		Mock<IBlobStore> source = new Mock<IBlobStore>();
		source.Setup(value => value.GetObjectAsync(s_namespace, s_blob, It.IsAny<LastAccessTrackingFlags>(), false, It.IsAny<CancellationToken>()))
			.Returns(async () =>
			{
				await Task.Yield();
				return new BlobContents(new CountingStream(() => Interlocked.Increment(ref disposed)), 0);
			});
		service.BlobStore = new[] { source.Object };
		Mock<ILogger> logger = new Mock<ILogger>();
		logger.Setup(value => value.IsEnabled(It.IsAny<LogLevel>())).Returns(true);
		Mock<ILoggerProvider> provider = new Mock<ILoggerProvider>();
		provider.Setup(value => value.CreateLogger(It.IsAny<string>())).Returns(logger.Object);
		TaskCompletionSource completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		const int ReadsPerRequest = 256;
		using IHost host = new HostBuilder().ConfigureWebHost(web => web
			.UseKestrel(options => options.Listen(IPAddress.Loopback, 0))
			.ConfigureLogging(logging => logging.ClearProviders().AddProvider(provider.Object))
			.ConfigureServices(services => services.AddSingleton<IHttpContextAccessor>(accessor))
			.Configure(app =>
			{
				app.Use((context, next) =>
				{
					TaskCompletionSource requestCompleted = completed;
					context.Response.OnCompleted(() =>
					{
						requestCompleted.SetResult();
						return Task.CompletedTask;
					});
					IHttpResponseFeature response = context.Features.Get<IHttpResponseFeature>()!;
					context.Features.Set<IHttpResponseFeature>(new CountingResponseFeature(response));
					return next(context);
				});
				app.UseMiddleware<RequestDisposalMiddleware>();
				app.Run(async context =>
				{
					CountingResponseFeature response = (CountingResponseFeature)context.Features.Get<IHttpResponseFeature>()!;
					Assert.AreEqual(1, response.CompletionRegistrations);
					await Parallel.ForEachAsync(Enumerable.Range(0, ReadsPerRequest), new ParallelOptions { MaxDegreeOfParallelism = 8 }, async (index, token) =>
					{
						BlobContents contents = await service.GetObjectAsync(s_namespace, s_blob, cancellationToken: token);
						Assert.IsTrue(contents.Stream.CanRead);
						if (index % 2 == 0)
						{
							await contents.DisposeAsync();
						}
					});
					Assert.AreEqual(1, response.CompletionRegistrations, "Parallel blob reads must not register response callbacks.");
					if (failRequest)
					{
						throw new InvalidOperationException("Request failed after parallel downloads.");
					}
					context.Response.StatusCode = StatusCodes.Status204NoContent;
				});
			})).Build();
		await host.StartAsync();
		IServer server = host.Services.GetRequiredService<IServer>();
		string address = server.Features.Get<IServerAddressesFeature>()!.Addresses.Single();
		using HttpClient client = new HttpClient();
		for (int request = 1; request <= 10; request++)
		{
			completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			using HttpResponseMessage response = await client.GetAsync(new Uri(address));
			Assert.AreEqual(failRequest ? HttpStatusCode.InternalServerError : HttpStatusCode.NoContent, response.StatusCode);
			await completed.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(request * ReadsPerRequest, Volatile.Read(ref disposed), "Each download must be disposed exactly once.");
		}
		await host.StopAsync();
		logger.Verify(value => value.Log(LogLevel.Error, It.IsAny<EventId>(), It.IsAny<It.IsAnyType>(), It.IsAny<Exception?>(), It.IsAny<Func<It.IsAnyType, Exception?, string>>()), failRequest ? Times.Exactly(10) : Times.Never());
		logger.Verify(value => value.Log(LogLevel.Error, It.IsAny<EventId>(), It.IsAny<It.IsAnyType>(), It.Is<Exception?>(exception => exception is InvalidOperationException), It.IsAny<Func<It.IsAnyType, Exception?, string>>()), failRequest ? Times.Exactly(10) : Times.Never());
	}

	[TestMethod]
	public async Task BlobReadFinishingAfterRequestCleanupIsStillDisposedAsync()
	{
		using DownloadFixture fixture = new DownloadFixture();
		HttpContextAccessor accessor = new HttpContextAccessor { HttpContext = new DefaultHttpContext() };
		RequestDisposalCollection resources = new RequestDisposalCollection();
		accessor.HttpContext.Features.Set(resources);
		BlobService service = CreateService(fixture, accessor);
		TaskCompletionSource<BlobContents> download = new TaskCompletionSource<BlobContents>(TaskCreationOptions.RunContinuationsAsynchronously);
		Mock<IBlobStore> source = new Mock<IBlobStore>();
		source.Setup(value => value.GetObjectAsync(s_namespace, s_blob, It.IsAny<LastAccessTrackingFlags>(), false, It.IsAny<CancellationToken>()))
			.Returns(download.Task);
		service.BlobStore = new[] { source.Object };
		Task<BlobContents> pending = service.GetObjectAsync(s_namespace, s_blob);
		await resources.DisposeAsync();
		accessor.HttpContext = null;
		int disposed = 0;
		await using BlobContents lateContents = new BlobContents(new CountingStream(() => disposed++), 0);
		download.SetResult(lateContents);
		await using BlobContents contents = await pending.WaitAsync(TimeSpan.FromSeconds(10));
		Assert.AreEqual(1, disposed);
	}

	private sealed class CountingStream(Action onDispose) : MemoryStream
	{
		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				onDispose();
			}
			base.Dispose(disposing);
		}
	}

	private sealed class CountingResponseFeature(IHttpResponseFeature inner) : IHttpResponseFeature
	{
		private int _completionRegistrations;
		public int CompletionRegistrations => Volatile.Read(ref _completionRegistrations);
		public int StatusCode { get => inner.StatusCode; set => inner.StatusCode = value; }
		public string? ReasonPhrase { get => inner.ReasonPhrase; set => inner.ReasonPhrase = value; }
		public IHeaderDictionary Headers { get => inner.Headers; set => inner.Headers = value; }
#pragma warning disable CS0618 // Forward the legacy interface property; response bodies use IHttpResponseBodyFeature.
		public Stream Body { get => inner.Body; set => inner.Body = value; }
#pragma warning restore CS0618
		public bool HasStarted => inner.HasStarted;
		public void OnStarting(Func<object, Task> callback, object state) => inner.OnStarting(callback, state);
		public void OnCompleted(Func<object, Task> callback, object state)
		{
			Interlocked.Increment(ref _completionRegistrations);
			inner.OnCompleted(callback, state);
		}
	}

	private static BlobService CreateService(DownloadFixture fixture, IHttpContextAccessor accessor, IBlobStore? cache = null)
	{
		Mock<IServiceProvider> provider = new Mock<IServiceProvider>();
		provider.Setup(value => value.GetService(typeof(MemoryBlobStore))).Returns(new MemoryBlobStore());
		Mock<INamespacePolicyResolver> policies = new Mock<INamespacePolicyResolver>();
		policies.Setup(value => value.GetPoliciesForNs(It.IsAny<NamespaceId>())).Returns(new NamespacePolicy());
		BlobService service = new BlobService(provider.Object,
			Mock.Of<IOptionsMonitor<UnrealCloudDDCSettings>>(value => value.CurrentValue == new UnrealCloudDDCSettings()),
			Mock.Of<IOptionsMonitor<JupiterSettings>>(value => value.CurrentValue == new JupiterSettings()),
			Mock.Of<IBlobIndex>(), Mock.Of<IReplicationLog>(), Mock.Of<IPeerStatusService>(), Mock.Of<IHttpClientFactory>(),
			Mock.Of<IServiceCredentials>(), policies.Object, accessor, new RequestTiming(), null,
			TracerProvider.Default.GetTracer("MultipartConsumers"), fixture.PayloadFactory, NullLogger<BlobService>.Instance, null);
		Mock<IBlobStore> source = new Mock<IBlobStore>();
		source.Setup(value => value.GetObjectAsync(s_namespace, s_blob, It.IsAny<LastAccessTrackingFlags>(), false, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId _, BlobId _, LastAccessTrackingFlags _, bool _, CancellationToken token) =>
				(await fixture.Backend.TryReadAsync("blob", cancellationToken: token))!);
		service.BlobStore = cache == null ? new[] { source.Object } : new[] { cache, source.Object };
		return service;
	}
}
