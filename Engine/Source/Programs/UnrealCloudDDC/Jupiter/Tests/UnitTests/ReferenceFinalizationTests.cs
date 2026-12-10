// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Net.Http.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Jupiter.Implementation.Objects;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using Moq.Protected;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class ReferenceFinalizationTests
{
	private static readonly NamespaceId s_ns = new("finalize-results");
	private static readonly BucketId s_bucket = new("bucket");
	private static readonly RefId s_key = RefId.FromName("key");
	private static readonly BlobId s_root = new("0100000000000000000000000000000000000000");
	private static readonly BlobId s_found = new("0200000000000000000000000000000000000000");
	private static readonly BlobId s_missing = new("0300000000000000000000000000000000000000");
	private static readonly Tracer s_tracer = TracerProvider.Default.GetTracer("finalize-results");
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task PartialFinalizeIndexesFoundBlobsAndWaitsForRootWorkAsync(bool contentIdMissing)
	{
		using Fixture fixture = new();
		TaskCompletionSource rootIndex = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource found = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Index.Setup(i => i.AddRefToBlobsAsync(s_ns, s_bucket, s_key, It.Is<BlobId[]>(ids => ids.Length == 1 && ids[0].Equals(s_root)), It.IsAny<CancellationToken>())).Returns(rootIndex.Task);
		fixture.Resolver.Setup(r => r.ResolveReferencesAsync(s_ns, It.IsAny<CbObject>(), It.IsAny<CancellationToken>()))
			.Returns(() => ItemsAsync(ReferenceResolutionItem.Found(s_found), contentIdMissing ? ReferenceResolutionItem.Missing(ContentId.FromBlobIdentifier(s_missing)) : ReferenceResolutionItem.Missing(s_missing)));
		using ResolutionExceptionCounter counter = new();
		Task<RefWriteResult> finalize = fixture.Service.FinalizeAsync(s_ns, s_bucket, s_key, s_root, _ => found.TrySetResult());
		try
		{
			await found.Task.WaitAsync(s_timeout);
			Assert.IsFalse(finalize.IsCompleted);
		}
		finally
		{
			rootIndex.TrySetResult();
		}
		RefWriteResult result = await finalize.WaitAsync(s_timeout);
		Assert.IsFalse(result.IsComplete);
		Assert.AreEqual(s_missing.ToString(), result.Needs[0].ToString());
		fixture.Store.Verify(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>()), Times.Never);
		fixture.Replication.Verify(r => r.InsertAddEventAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<DateTime?>()), Times.Never);
		fixture.Index.Verify(i => i.AddRefToBlobsAsync(s_ns, s_bucket, s_key, It.Is<BlobId[]>(ids => ids.Length == 1 && ids[0].Equals(s_found)), It.IsAny<CancellationToken>()), Times.Once);
		Assert.AreEqual(0, counter.Count);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task StoreNeedsControlsAddReplicationAsync(bool needs)
	{
		using Fixture fixture = new();
		RefWriteResult storeResult = needs ? new(new ContentHash[] { s_missing }) : RefWriteResult.Complete;
		fixture.Store.Setup(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>())).ReturnsAsync(storeResult);
		fixture.Resolver.Setup(r => r.ResolveReferencesAsync(s_ns, It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(() => ItemsAsync(ReferenceResolutionItem.Found(s_found)));
		RefWriteResult result = await fixture.Service.FinalizeAsync(s_ns, s_bucket, s_key, s_root);
		Assert.AreSame(storeResult, result);
		fixture.Replication.Verify(r => r.InsertAddEventAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<DateTime?>()), needs ? Times.Never : Times.Once);
	}

	[TestMethod]
	public async Task CallbackFailureStillWaitsForStartedIndexWorkAsync()
	{
		using Fixture fixture = new();
		TaskCompletionSource pendingIndex = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource callback = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Index.Setup(i => i.AddRefToBlobsAsync(s_ns, s_bucket, s_key, It.Is<BlobId[]>(ids => ids[0].Equals(s_found)), It.IsAny<CancellationToken>())).Returns(pendingIndex.Task);
		fixture.Resolver.Setup(r => r.ResolveReferencesAsync(s_ns, It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(() => ItemsAsync(ReferenceResolutionItem.Found(s_found)));
		InvalidOperationException failure = new("callback failed");
		Task<RefWriteResult> finalize = fixture.Service.FinalizeAsync(s_ns, s_bucket, s_key, s_root, _ =>
		{
			callback.TrySetResult();
			throw failure;
		});
		try
		{
			await callback.Task.WaitAsync(s_timeout);
			Assert.IsFalse(finalize.IsCompleted);
		}
		finally
		{
			pendingIndex.TrySetResult();
		}
		InvalidOperationException observed = await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => finalize.WaitAsync(s_timeout));
		Assert.AreSame(failure, observed);
		fixture.Store.Verify(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task UpstreamNeedsReturnsWithoutDomainExceptionsAsync(bool needs)
	{
		Mock<HttpMessageHandler> handler = new();
		using HttpMessageHandler ownedHandler = handler.Object;
		ContentHash[] expected = needs ? new ContentHash[] { s_missing } : Array.Empty<ContentHash>();
		using HttpResponseMessage response = new(HttpStatusCode.OK) { Content = JsonContent.Create(new PutObjectResponse(expected)) };
		handler.Protected().Setup<Task<HttpResponseMessage>>("SendAsync", ItExpr.Is<HttpRequestMessage>(r => r.Method == HttpMethod.Post), ItExpr.IsAny<CancellationToken>()).ReturnsAsync(response);
		using HttpClient client = new(ownedHandler, disposeHandler: false);
		IHttpClientFactory factory = Mock.Of<IHttpClientFactory>(f => f.CreateClient(It.IsAny<string>()) == client);
		UpstreamReferenceStore store = new(Options(new UpstreamRelaySettings { ConnectionString = "http://upstream.test/" }), factory, Mock.Of<IServiceCredentials>());
		using ResolutionExceptionCounter counter = new();
		RefWriteResult result = await store.FinalizeAsync(s_ns, s_bucket, s_key, s_root, default);
		Assert.AreEqual(!needs, result.IsComplete);
		CollectionAssert.AreEqual(expected.Select(h => h.ToString()).ToArray(), result.Needs.Select(h => h.ToString()).ToArray());
		Assert.AreEqual(0, counter.Count);
		await Assert.ThrowsExactlyAsync<ObjectDisposedException>(() => response.Content.ReadAsStreamAsync());
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CacheWaitsForUpstreamAndRetainsIncompleteNeedsAsync(bool needs)
	{
		Mock<IReferencesStore> cache = new(MockBehavior.Strict), upstream = new(MockBehavior.Strict);
		TaskCompletionSource<RefWriteResult> response = new(TaskCreationOptions.RunContinuationsAsynchronously);
		upstream.Setup(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>())).Returns(response.Task);
		cache.Setup(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>())).ReturnsAsync(RefWriteResult.Complete);
		Task<RefWriteResult> finalize = CacheReferencesStore.FinalizeCacheAsync(cache.Object, upstream.Object, s_ns, s_bucket, s_key, s_root, default);
		cache.Verify(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>()), Times.Never);
		response.SetResult(needs ? new(new ContentHash[] { s_missing }) : RefWriteResult.Complete);
		RefWriteResult result = await finalize.WaitAsync(s_timeout);
		Assert.AreEqual(!needs, result.IsComplete);
		cache.Verify(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>()), needs ? Times.Never : Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MemoryCacheFinalizesOnlyAfterSuccessfulStoreResultAsync(bool needs)
	{
		Mock<IReferencesStore> actual = new();
		actual.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()))
			.ReturnsAsync(new RefRecord(s_ns, s_bucket, s_key, DateTime.UtcNow, CbObject.Empty.GetView().ToArray(), s_root, false));
		TaskCompletionSource<RefWriteResult> response = new(TaskCreationOptions.RunContinuationsAsynchronously);
		actual.Setup(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>())).Returns(response.Task);
		MemoryCachedReferencesStore cache = new(actual.Object, Options(new MemoryCacheReferencesSettings()), s_tracer);
		await cache.PutAsync(s_ns, s_bucket, s_key, s_root, CbObject.Empty.GetView().ToArray(), false);
		Task<RefWriteResult> finalize = cache.FinalizeAsync(s_ns, s_bucket, s_key, s_root, default);
		RefRecord? pending = await cache.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default);
		Assert.IsNotNull(pending);
		Assert.IsFalse(pending.IsFinalized);
		response.SetResult(needs ? new(new ContentHash[] { s_missing }) : RefWriteResult.Complete);
		await finalize.WaitAsync(s_timeout);
		RefRecord? completed = await cache.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default);
		Assert.IsNotNull(completed);
		Assert.AreEqual(!needs, completed.IsFinalized);
	}

	[TestMethod]
	public async Task CancellationDuringIndexingWaitsForStartedWorkAndDoesNotFinalizeAsync()
	{
		using Fixture fixture = new();
		using CancellationTokenSource cancellation = new(s_timeout);
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource rootIndex = new(TaskCreationOptions.RunContinuationsAsynchronously);
		fixture.Index.Setup(i => i.AddRefToBlobsAsync(s_ns, s_bucket, s_key, It.Is<BlobId[]>(ids => ids[0].Equals(s_root)), It.IsAny<CancellationToken>())).Returns(rootIndex.Task);
		fixture.Index.Setup(i => i.AddRefToBlobsAsync(s_ns, s_bucket, s_key, It.Is<BlobId[]>(ids => ids[0].Equals(s_found)), It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, BucketId bucket, RefId key, BlobId[] blobs, CancellationToken token) =>
			{
				entered.TrySetResult();
				await Task.Delay(Timeout.InfiniteTimeSpan, token);
			});
		fixture.Resolver.Setup(r => r.ResolveReferencesAsync(s_ns, It.IsAny<CbObject>(), It.IsAny<CancellationToken>())).Returns(() => ItemsAsync(ReferenceResolutionItem.Found(s_found)));
		Task<RefWriteResult> finalize = fixture.Service.FinalizeAsync(s_ns, s_bucket, s_key, s_root, cancellationToken: cancellation.Token);
		try
		{
			await entered.Task.WaitAsync(s_timeout);
			await cancellation.CancelAsync();
			Assert.IsFalse(finalize.IsCompleted);
		}
		finally
		{
			rootIndex.TrySetResult();
		}
		await Assert.ThrowsAsync<OperationCanceledException>(() => finalize.WaitAsync(s_timeout));
		fixture.Store.Verify(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>()), Times.Never);
		fixture.Replication.Verify(r => r.InsertAddEventAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<DateTime?>()), Times.Never);
	}

	[TestMethod]
	public async Task FailedUpstreamFinalizationLeavesBothCachesUnfinalizedAsync()
	{
		Mock<IReferencesStore> actual = new();
		actual.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()))
			.ReturnsAsync(new RefRecord(s_ns, s_bucket, s_key, DateTime.UtcNow, CbObject.Empty.GetView().ToArray(), s_root, false));
		InvalidOperationException failure = new("upstream unavailable");
		actual.Setup(s => s.FinalizeAsync(s_ns, s_bucket, s_key, s_root, It.IsAny<CancellationToken>())).ThrowsAsync(failure);
		MemoryCachedReferencesStore memoryCache = new(actual.Object, Options(new MemoryCacheReferencesSettings()), s_tracer);
		await memoryCache.PutAsync(s_ns, s_bucket, s_key, s_root, CbObject.Empty.GetView().ToArray(), false);
		InvalidOperationException observed = await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => memoryCache.FinalizeAsync(s_ns, s_bucket, s_key, s_root, default));
		Assert.AreSame(failure, observed);
		RefRecord? record = await memoryCache.TryGetAsync(s_ns, s_bucket, s_key, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default);
		Assert.IsNotNull(record);
		Assert.IsFalse(record.IsFinalized);
		Mock<IReferencesStore> cache = new(MockBehavior.Strict);
		observed = await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => CacheReferencesStore.FinalizeCacheAsync(cache.Object, actual.Object, s_ns, s_bucket, s_key, s_root, default));
		Assert.AreSame(failure, observed);
		cache.VerifyNoOtherCalls();
	}

	private static async IAsyncEnumerable<ReferenceResolutionItem> ItemsAsync(params ReferenceResolutionItem[] items)
	{
		await Task.Yield();
		foreach (ReferenceResolutionItem item in items)
		{
			yield return item;
		}
	}

	private static IOptionsMonitor<T> Options<T>(T settings) where T : class => Mock.Of<IOptionsMonitor<T>>(s => s.CurrentValue == settings);

	private sealed class Fixture : IDisposable
	{
		private readonly Meter _meter = new("finalize-results");
		public Mock<IReferencesStore> Store { get; } = new();
		public Mock<IReferenceResolver> Resolver { get; } = new();
		public Mock<IBlobIndex> Index { get; } = new();
		public Mock<IReplicationLog> Replication { get; } = new();
		public ObjectService Service { get; }

		public Fixture()
		{
			CbWriter writer = new();
			writer.BeginObject();
			writer.WriteBinaryAttachment("attachment", s_found.AsIoHash());
			writer.EndObject();
			RefRecord record = new(s_ns, s_bucket, s_key, DateTime.UtcNow, writer.ToByteArray(), s_root, false);
			Store.Setup(s => s.TryGetAsync(s_ns, s_bucket, s_key, It.IsAny<IReferencesStore.FieldFlags>(), It.IsAny<IReferencesStore.OperationFlags>(), It.IsAny<CancellationToken>())).ReturnsAsync(record);
			Service = new(new RequestTiming(), Store.Object, Mock.Of<IBlobService>(), Resolver.Object, Replication.Object, Index.Object,
				Mock.Of<ILastAccessTracker<LastAccessRecord>>(), s_tracer, Options(new UnrealCloudDDCSettings { EnableBucketStatsTracking = false, RefFinalizeResolveMaxParallel = 2 }), _meter);
		}

		public void Dispose() => _meter.Dispose();
	}
}
