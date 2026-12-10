// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.AspNet;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Builder;
using Microsoft.AspNetCore.Hosting;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Http.Features;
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
public class RequestTimingTests
{
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MiddlewarePreservesForegroundHeadersAndTrailersAsync(bool trailers)
	{
		using IHost host = await new HostBuilder().ConfigureWebHost(webHost => webHost.UseTestServer()
			.ConfigureServices(services =>
			{
				services.AddServerTiming();
				services.AddSingleton<RequestTiming>();
			})
			.Configure(app =>
			{
				app.UseMiddleware<RequestTimingMiddleware>();
				app.UseMiddleware<ServerTimingMiddleware>();
				app.Run(async context =>
				{
					RequestTiming timing = context.RequestServices.GetRequiredService<RequestTiming>();
					using (IDisposable? metric = timing.CreateScope("foreground", "storage operation"))
					{
						Assert.IsNotNull(metric);
						await Task.Yield();
					}
					await context.Response.WriteAsync("ok");
				});
			})).StartAsync();
		TestServer server = host.GetTestServer();

		ResponseTrailersFeature trailerFeature = new();
		HttpContext response = await server.SendAsync(context =>
		{
			if (trailers)
			{
				context.Request.Headers.TE = "trailers";
				context.Features.Set<IHttpResponseTrailersFeature>(trailerFeature);
			}
		}).WaitAsync(s_timeout);
		await response.Response.Body.CopyToAsync(Stream.Null).WaitAsync(s_timeout);

		string value = (trailers ? trailerFeature.Trailers : response.Response.Headers)["Server-Timing"].ToString();
		StringAssert.Contains(value, "foreground;dur=", StringComparison.Ordinal);
		StringAssert.Contains(value, "storage operation", StringComparison.Ordinal);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CompletionInvalidatesInheritedCollectorsAndExistingScopesAsync(bool failRequest)
	{
		RequestTiming timing = new();
		ServerTiming collector = new();
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		Task lateWork = Task.CompletedTask;
		RequestTimingMiddleware middleware = new(async context =>
		{
			IDisposable? lateMetric = timing.CreateScope("late", null);
			Assert.IsNotNull(lateMetric);
			lateWork = Task.Run(async () =>
			{
				await release.Task.WaitAsync(s_timeout);
				lateMetric.Dispose();
				Assert.IsNull(timing.CreateScope("after-completion", null));
			});
			await Task.Yield();
			if (failRequest)
			{
				throw new InvalidOperationException("Request failed");
			}
		});

		try
		{
			Task request = middleware.InvokeAsync(new DefaultHttpContext(), timing, collector);
			if (failRequest)
			{
				await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => request);
			}
			else
			{
				await request;
			}
			Assert.IsNull(timing.CreateScope("outside-request", null));
		}
		finally
		{
			release.TrySetResult();
			await lateWork.WaitAsync(s_timeout);
		}
		Assert.AreEqual(0, collector.Metrics.Count);
	}

	[TestMethod]
	public async Task ConcurrentRequestsUseSeparateCollectorsAsync()
	{
		RequestTiming timing = new();
		ServerTiming first = new();
		ServerTiming second = new();
		TaskCompletionSource bothEntered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int entered = 0;
		async Task RequestAsync(ServerTiming collector, string name)
		{
			using IDisposable request = timing.BeginRequest(collector);
			if (Interlocked.Increment(ref entered) == 2)
			{
				bothEntered.SetResult();
			}
			await bothEntered.Task.WaitAsync(s_timeout);
			using IDisposable? metric = timing.CreateScope(name, null);
			Assert.IsNotNull(metric);
		}

		await Task.WhenAll(RequestAsync(first, "first"), RequestAsync(second, "second"));
		Assert.AreEqual(1, first.Metrics.Count);
		Assert.AreEqual(1, second.Metrics.Count);
		StringAssert.StartsWith(string.Join(",", first.Metrics), "first;", StringComparison.Ordinal);
		StringAssert.StartsWith(string.Join(",", second.Metrics), "second;", StringComparison.Ordinal);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RemoteBlobCheckDoesNotAccessNullOrDisposedRequestServicesAsync(bool disposedFeatures)
	{
		Mock<HttpContext> context = new(MockBehavior.Strict);
		if (disposedFeatures)
		{
			context.SetupGet(x => x.RequestServices).Throws(new ObjectDisposedException("Collection", "IFeatureCollection has been disposed."));
		}
		else
		{
			context.SetupGet(x => x.RequestServices).Returns((IServiceProvider)null!);
		}
		IHttpContextAccessor accessor = Mock.Of<IHttpContextAccessor>(x => x.HttpContext == context.Object);
		RequestTiming timing = new();
		ServerTiming collector = new();
		using IDisposable requestTiming = timing.BeginRequest(collector);
		NamespaceId ns = new("request-timing");
		BlobId id = new(new byte[20]);
		Mock<IBlobIndex> index = new();
		index.Setup(x => x.GetBlobRegionsAsync(ns, id, It.IsAny<CancellationToken>())).ReturnsAsync(new List<string> { "remote" });
		Mock<IServiceProvider> provider = new();
		provider.Setup(x => x.GetService(typeof(MemoryBlobStore))).Returns(new MemoryBlobStore());
		Tracer tracer = TracerProvider.Default.GetTracer("request-timing-tests");
		BufferedPayloadFactory payloadFactory = new(Options(new BufferedPayloadOptions()), tracer, NullLogger<BufferedPayloadFactory>.Instance);
		BlobService blobs = new(provider.Object, Options(new UnrealCloudDDCSettings()), Options(new JupiterSettings { CurrentSite = "local" }),
			index.Object, Mock.Of<IReplicationLog>(), Mock.Of<IPeerStatusService>(), Mock.Of<IHttpClientFactory>(), Mock.Of<IServiceCredentials>(),
			Mock.Of<INamespacePolicyResolver>(), accessor, timing, null, tracer, payloadFactory, NullLogger<BlobService>.Instance, null);

		Assert.IsTrue(await blobs.ExistsInRemoteAsync(ns, id, CancellationToken.None));
		Assert.AreEqual(1, collector.Metrics.Count);
		context.VerifyGet(x => x.RequestServices, Times.Never);
	}

	private static IOptionsMonitor<T> Options<T>(T value) where T : class => Mock.Of<IOptionsMonitor<T>>(x => x.CurrentValue == value);

	private sealed class ResponseTrailersFeature : IHttpResponseTrailersFeature
	{
		public IHeaderDictionary Trailers { get; set; } = new HeaderDictionary();
	}
}
