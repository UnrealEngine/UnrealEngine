// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Amazon.S3;
using Amazon.S3.Model;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.Controllers;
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

namespace Jupiter.Tests.Unit;

[TestClass]
public class BlobStorageValidationTests
{
	private static readonly NamespaceId s_namespace = new("storage-validation");
	private static readonly BlobId s_blob = BlobId.FromBlob([1]);

	[TestMethod]
	[DataRow(false, false, true)]
	[DataRow(false, true, true)]
	[DataRow(false, false, false)]
	[DataRow(false, true, false)]
	[DataRow(true, false, true)]
	[DataRow(true, true, true)]
	public async Task ForcedRemoteHeadChecksStorageDespiteContradictoryIndexAsync(bool peer, bool present, bool serviceIndex)
	{
		using StorageHost upstream = new(new NamespacePolicy { UseBlobIndexForExists = serviceIndex, UseBlobIndexForSlowExists = true });
		await upstream.Host.StartAsync();
		upstream.Index.Setup(index => index.BlobExistsInRegionAsync(s_namespace, s_blob, null, It.IsAny<CancellationToken>())).ReturnsAsync(!present);
		upstream.SetS3Presence(s_namespace, peer ? !present : present);
		if (peer && present)
		{
			await upstream.Host.Services.GetRequiredService<FileSystemStore>().PutObjectAsync(s_namespace, new byte[] { 1 }, s_blob);
		}
		using TestClientFactory clients = new(() => upstream.Host.GetTestServer().CreateHandler());
		IBlobStore remote = CreateRemote(peer, clients);

		Assert.AreEqual(!present, await remote.ExistsAsync(s_namespace, s_blob, forceCheck: false));
		int indexCalls = upstream.Index.Invocations.Count;
		Assert.AreEqual(present, await remote.ExistsAsync(s_namespace, s_blob, forceCheck: true));

		Assert.AreEqual(indexCalls, upstream.Index.Invocations.Count, "Forced HEAD must bypass both index levels.");
		upstream.S3.Verify(s3 => s3.GetObjectMetadataAsync(It.IsAny<string>(), It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Exactly(peer ? 0 : 1));
	}

	[TestMethod]
	[DataRow(true)]
	[DataRow(false)]
	public async Task ForcedHeadDoesNotUseFallbackOrRemoteRegionIndexAsync(bool fallback)
	{
		NamespaceId fallbackNamespace = new("fallback");
		using StorageHost upstream = new(new NamespacePolicy { UseBlobIndexForExists = true, FallbackNamespace = fallback ? fallbackNamespace : null, OnDemandReplication = true });
		await upstream.Host.StartAsync();
		upstream.Index.Setup(index => index.BlobExistsInRegionAsync(s_namespace, s_blob, null, It.IsAny<CancellationToken>())).ReturnsAsync(false);
		upstream.Index.Setup(index => index.BlobExistsInRegionAsync(fallbackNamespace, s_blob, null, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		upstream.Index.Setup(index => index.GetBlobRegionsAsync(s_namespace, s_blob, It.IsAny<CancellationToken>())).ReturnsAsync(["remote"]);
		upstream.SetS3Presence(s_namespace, false);
		upstream.SetS3Presence(fallbackNamespace, true);
		using TestClientFactory clients = new(() => upstream.Host.GetTestServer().CreateHandler());
		IBlobStore relay = CreateRemote(false, clients);

		Assert.IsTrue(await relay.ExistsAsync(s_namespace, s_blob, forceCheck: false));
		int indexCalls = upstream.Index.Invocations.Count;
		Assert.IsFalse(await relay.ExistsAsync(s_namespace, s_blob, forceCheck: true));
		Assert.AreEqual(indexCalls, upstream.Index.Invocations.Count);
		upstream.S3.Verify(s3 => s3.GetObjectMetadataAsync("fallback", It.IsAny<string>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(403)]
	[DataRow(503)]
	public async Task S3MetadataFailureIsNotPresenceOrAbsenceAsync(int status)
	{
		using StorageHost upstream = new(new NamespacePolicy());
		await upstream.Host.StartAsync();
		AmazonS3Exception failure = new("Metadata unavailable") { StatusCode = (HttpStatusCode)status };
		upstream.S3.Setup(s3 => s3.GetObjectMetadataAsync("bucket", s_blob.AsS3Key(), It.IsAny<CancellationToken>())).ThrowsAsync(failure);

		RemoteServiceException error = await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => upstream.Host.Services.GetRequiredService<IBlobService>().ExistsInRootStoreAsync(s_namespace, s_blob));
		Assert.AreSame(failure, error.InnerException);
		using HttpClient client = upstream.Host.GetTestClient();
		using HttpRequestMessage request = new(HttpMethod.Head, $"/api/v1/blobs/{s_namespace}/{s_blob}?forceCheck=true");
		using HttpResponseMessage response = await client.SendAsync(request);
		Assert.AreEqual(HttpStatusCode.ServiceUnavailable, response.StatusCode);
		Assert.IsFalse(response.Headers.Contains(CommonHeaders.StorageChecked));
	}

	[TestMethod]
	public async Task S3MetadataCancellationPropagatesAsync()
	{
		using StorageHost upstream = new(new NamespacePolicy());
		await upstream.Host.StartAsync();
		using CancellationTokenSource cancelled = new();
		await cancelled.CancelAsync();
		upstream.S3.Setup(s3 => s3.GetObjectMetadataAsync("bucket", s_blob.AsS3Key(), cancelled.Token)).ThrowsAsync(new OperationCanceledException(cancelled.Token));
		await Assert.ThrowsAsync<OperationCanceledException>(() => upstream.Host.Services.GetRequiredService<IBlobService>().ExistsInRootStoreAsync(s_namespace, s_blob, cancelled.Token));
	}

	[TestMethod]
	[DataRow(false, 200, null)]
	[DataRow(false, 404, null)]
	[DataRow(true, 200, null)]
	[DataRow(true, 404, null)]
	[DataRow(false, 200, "false")]
	[DataRow(true, 404, "false")]
	[DataRow(false, 503, "true")]
	[DataRow(true, 503, "true")]
	public async Task ForcedRemoteHeadRejectsUnconfirmedResponsesAsync(bool peer, int status, string? acknowledgement)
	{
		HttpMethod? requestMethod = null;
		string? requestQuery = null;
		using TestClientFactory clients = new(() => new ResponseHandler((request, _) =>
		{
			requestMethod = request.Method;
			requestQuery = request.RequestUri?.Query;
			return Task.FromResult(Response((HttpStatusCode)status, acknowledgement));
		}));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => CreateRemote(peer, clients).ExistsAsync(s_namespace, s_blob, forceCheck: true));

		Assert.AreEqual(HttpMethod.Head, requestMethod);
		Assert.IsNotNull(requestQuery);
		StringAssert.Contains(requestQuery, "forceCheck=true", StringComparison.Ordinal);
		if (peer)
		{
			StringAssert.Contains(requestQuery, "storageLayers=FileSystemStore", StringComparison.Ordinal);
		}
	}

	[TestMethod]
	[DataRow(false, 200)]
	[DataRow(false, 404)]
	[DataRow(true, 200)]
	[DataRow(true, 404)]
	public async Task OrdinaryRemoteHeadRemainsCompatibleWithOlderUpstreamsAsync(bool peer, int status)
	{
		string? requestQuery = null;
		using TestClientFactory clients = new(() => new ResponseHandler((request, _) =>
		{
			requestQuery = request.RequestUri?.Query;
			return Task.FromResult(Response((HttpStatusCode)status, null));
		}));
		Assert.AreEqual(status == 200, await CreateRemote(peer, clients).ExistsAsync(s_namespace, s_blob, forceCheck: false));
		Assert.IsNotNull(requestQuery);
		Assert.IsFalse(requestQuery.Contains("forceCheck", StringComparison.Ordinal));
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task ForcedRemoteTransportFailuresAreInconclusiveAsync(bool peer, bool timeout)
	{
		using TestClientFactory clients = new(() => new ResponseHandler((_, _) => Task.FromException<HttpResponseMessage>(timeout ? new TaskCanceledException("Timeout") : new HttpRequestException("Disconnected"))));
		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => CreateRemote(peer, clients).ExistsAsync(s_namespace, s_blob, forceCheck: true));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ForcedRemoteCancellationPropagatesAsync(bool peer)
	{
		TaskCompletionSource started = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using TestClientFactory clients = new(() => new ResponseHandler(async (_, token) =>
		{
			started.SetResult();
			await Task.Delay(Timeout.Infinite, token);
			throw new InvalidOperationException("Cancellation expected");
		}));
		using CancellationTokenSource cancelled = new();
		TimeSpan timeout = TimeSpan.FromSeconds(10);
		Task<bool> check = CreateRemote(peer, clients).ExistsAsync(s_namespace, s_blob, forceCheck: true, cancelled.Token);
		try
		{
			await Task.WhenAny(started.Task, check).WaitAsync(timeout);
			Assert.IsTrue(started.Task.IsCompletedSuccessfully, "The check completed before the handler started.");
			await cancelled.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => check.WaitAsync(timeout));
		}
		finally
		{
			await cancelled.CancelAsync();
			try
			{
				await check.WaitAsync(timeout);
			}
			catch (OperationCanceledException) when (cancelled.IsCancellationRequested)
			{
			}
		}
	}

	[TestMethod]
	[DataRow(404, 200, true)]
	[DataRow(404, 503, null)]
	[DataRow(404, 404, false)]
	[DataRow(200, 503, true)]
	public async Task ForcedPeerAbsenceRequiresAllPeersAsync(int firstStatus, int lastStatus, bool? expected)
	{
		TaskCompletionSource started = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		using TestClientFactory clients = new(() => new ResponseHandler(async (request, token) =>
		{
			if (request.RequestUri!.Host == "last")
			{
				started.SetResult();
				await release.Task.WaitAsync(token);
				return Response((HttpStatusCode)lastStatus, "true");
			}
			return Response((HttpStatusCode)firstStatus, "true");
		}));
		IBlobStore peer = CreateRemote(true, clients, ["first", "last"]);
		using CancellationTokenSource cancellation = new();
		TimeSpan timeout = TimeSpan.FromSeconds(10);
		Task<bool> check = peer.ExistsAsync(s_namespace, s_blob, forceCheck: true, cancellation.Token);
		try
		{
			await Task.WhenAny(started.Task, check).WaitAsync(timeout);
			Assert.IsTrue(started.Task.IsCompletedSuccessfully, "The check completed before the last peer's handler started.");
			Assert.IsFalse(check.IsCompleted, "The remaining peer request must be observed.");
			release.SetResult();
			if (expected.HasValue)
			{
				Assert.AreEqual(expected.Value, await check.WaitAsync(timeout));
			}
			else
			{
				await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => check.WaitAsync(timeout));
			}
		}
		finally
		{
			release.TrySetResult();
			await cancellation.CancelAsync();
			try
			{
				await check.WaitAsync(timeout);
			}
			catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
			{
			}
			catch (RemoteServiceException) when (!expected.HasValue)
			{
				// Observe the expected remote failure without replacing an earlier assertion failure.
			}
		}
	}

	[TestMethod]
	public async Task ForcedPeerDiscoveryFailureDoesNotStartRequestsAsync()
	{
		Mock<IPeerServiceDiscovery> discovery = new();
		discovery.Setup(value => value.FindOtherInstances(It.IsAny<CancellationToken>())).Returns(FailingDiscovery());
		Mock<IHttpClientFactory> clients = new(MockBehavior.Strict);
		PeerBlobStore peer = new(discovery.Object, clients.Object, Mock.Of<IServiceCredentials>(), NullLogger<PeerBlobStore>.Instance);

		await Assert.ThrowsExactlyAsync<RemoteServiceException>(() => peer.ExistsAsync(s_namespace, s_blob, forceCheck: true));
		clients.VerifyNoOtherCalls();

		static async IAsyncEnumerable<string> FailingDiscovery()
		{
			await Task.CompletedTask;
			yield return "first";
			throw new HttpRequestException("Discovery unavailable");
		}
	}

	[TestMethod]
	public async Task ForcedPeerCheckWithNoPeersConfirmsAbsenceAsync()
	{
		Mock<IHttpClientFactory> clients = new(MockBehavior.Strict);
		Assert.IsFalse(await CreateRemote(true, clients.Object, []).ExistsAsync(s_namespace, s_blob, forceCheck: true));
		clients.VerifyNoOtherCalls();
	}

	private static IBlobStore CreateRemote(bool peer, IHttpClientFactory clients, string[]? instances = null)
	{
		IServiceCredentials credentials = Mock.Of<IServiceCredentials>();
		if (!peer)
		{
			return new RelayBlobStore(Monitor(new UpstreamRelaySettings { ConnectionString = "http://upstream/" }), clients, credentials);
		}
		Mock<IPeerServiceDiscovery> discovery = new();
		discovery.Setup(value => value.FindOtherInstances(It.IsAny<CancellationToken>())).Returns((instances ?? ["upstream"]).ToAsyncEnumerable());
		return new PeerBlobStore(discovery.Object, clients, credentials, NullLogger<PeerBlobStore>.Instance);
	}

	private static HttpResponseMessage Response(HttpStatusCode status, string? acknowledgement)
	{
		HttpResponseMessage response = new(status);
		if (acknowledgement != null)
		{
			response.Headers.Add(CommonHeaders.StorageChecked, acknowledgement);
		}
		return response;
	}

	private static IOptionsMonitor<T> Monitor<T>(T value) where T : class => Mock.Of<IOptionsMonitor<T>>(monitor => monitor.CurrentValue == value);

	private sealed class ResponseHandler(Func<HttpRequestMessage, CancellationToken, Task<HttpResponseMessage>> send) : HttpMessageHandler
	{
		protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request, CancellationToken cancellationToken) => send(request, cancellationToken);
	}

	private sealed class TestClientFactory(Func<HttpMessageHandler> createHandler) : IHttpClientFactory, IDisposable
	{
		private readonly List<HttpClient> _clients = new();
		public HttpClient CreateClient(string name)
		{
			HttpClient client = new(createHandler());
			_clients.Add(client);
			return client;
		}
		public void Dispose()
		{
			foreach (HttpClient client in _clients)
			{
				client.Dispose();
			}
		}
	}

	private sealed class StorageHost : IDisposable
	{
		private readonly string _directory = Path.Combine(Path.GetTempPath(), "storage-validation-" + Guid.NewGuid().ToString("N"));
		public Mock<IBlobIndex> Index { get; } = new(MockBehavior.Strict);
		public Mock<IAmazonS3> S3 { get; } = new(MockBehavior.Strict);
		public IHost Host { get; }

		public StorageHost(NamespacePolicy policy)
		{
			Host = new HostBuilder().ConfigureWebHost(web => web.UseTestServer().ConfigureServices(services =>
			{
				Tracer tracer = TracerProvider.Default.GetTracer("storage-validation");
				services.AddLogging();
				services.AddControllers().AddApplicationPart(typeof(BlobsController).Assembly);
				services.AddAuthorization();
				services.AddSingleton(_ => new Meter("storage-validation"));
				services.AddSingleton(tracer);
				services.AddSingleton(Index.Object);
				services.AddSingleton(S3.Object);
				services.AddSingleton(Monitor(new UnrealCloudDDCSettings { StorageImplementations = ["FileSystem", "S3"], EnableOnDemandReplication = true }));
				services.AddSingleton(Monitor(new JupiterSettings { CurrentSite = "local" }));
				services.AddSingleton(Monitor(new S3Settings { BucketName = "bucket", UseBlobIndexForExistsCheck = true, StoragePoolBucketOverride = new() { ["fallback"] = "fallback" } }));
				services.AddSingleton(Monitor(new FilesystemSettings { RootDir = _directory }));
				Mock<INamespacePolicyResolver> policies = new(MockBehavior.Strict);
				policies.Setup(value => value.GetPoliciesForNs(s_namespace)).Returns(policy);
				policies.Setup(value => value.GetPoliciesForNs(new NamespaceId("fallback"))).Returns(new NamespacePolicy { StoragePool = "fallback", UseBlobIndexForExists = true });
				services.AddSingleton(policies.Object);
				services.AddSingleton(Mock.Of<IReplicationLog>());
				services.AddSingleton(Mock.Of<IPeerStatusService>());
				services.AddSingleton(Mock.Of<IHttpClientFactory>());
				services.AddSingleton(Mock.Of<IServiceCredentials>());
				services.AddSingleton(Mock.Of<IHttpContextAccessor>());
				services.AddSingleton(Mock.Of<IRequestHelper>());
				services.AddSingleton(Mock.Of<Serilog.IDiagnosticContext>());
				services.AddSingleton(new NginxRedirectHelper(Monitor(new NginxSettings())));
				services.AddSingleton(new RequestTiming());
				services.AddSingleton(new BufferedPayloadFactory(Monitor(new BufferedPayloadOptions()), tracer, NullLogger<BufferedPayloadFactory>.Instance));
				services.AddSingleton<FilesystemUsageTracker>();
				services.AddSingleton<FileSystemStore>();
				services.AddSingleton<S3StorageBackendFactory>();
				services.AddSingleton<AmazonS3Store>();
				services.AddSingleton<IBlobService, BlobService>();
			}).Configure(app =>
			{
				app.UseRouting();
				app.UseAuthorization();
				app.UseEndpoints(endpoints => endpoints.MapControllers().AllowAnonymous());
			})).Build();
		}

		public void SetS3Presence(NamespaceId ns, bool present)
		{
			string bucket = ns == s_namespace ? "bucket" : "fallback";
			Moq.Language.Flow.ISetup<IAmazonS3, Task<GetObjectMetadataResponse>> setup = S3.Setup(s3 => s3.GetObjectMetadataAsync(bucket, s_blob.AsS3Key(), It.IsAny<CancellationToken>()));
			if (present)
			{
				setup.ReturnsAsync(new GetObjectMetadataResponse());
			}
			else
			{
				setup.ThrowsAsync(new AmazonS3Exception("Missing") { StatusCode = HttpStatusCode.NotFound });
			}
		}

		public void Dispose()
		{
			Host.Dispose();
			if (Directory.Exists(_directory))
			{
				Directory.Delete(_directory, recursive: true);
			}
		}
	}
}
