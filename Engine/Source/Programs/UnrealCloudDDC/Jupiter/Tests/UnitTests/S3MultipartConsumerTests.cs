// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.TestHost;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Hosting;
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
			.Configure(app => app.Run(async context =>
			{
				accessor.HttpContext = context;
				// Completion callbacks run in reverse registration order, after download cleanup.
				context.Response.OnCompleted(() => { completed.SetResult(); return Task.CompletedTask; });
				BlobContents contents = await service.GetObjectAsync(s_namespace, s_blob);
				if (discard)
				{
					context.Response.StatusCode = StatusCodes.Status415UnsupportedMediaType;
					return;
				}
				await Results.Stream(contents.Stream, "application/octet-stream", enableRangeProcessing: true).ExecuteAsync(context);
			}))).Build();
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
