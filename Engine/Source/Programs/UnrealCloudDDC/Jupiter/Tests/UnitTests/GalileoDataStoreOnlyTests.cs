// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class GalileoDataStoreOnlyTests
{
	private static readonly NamespaceId s_namespace = new NamespaceId("forced-datastore");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_ref = RefId.FromName("record");
	private static readonly BlobId s_blob = BlobId.FromBlob([1, 2, 3]);
	private static readonly ContentId s_cid = ContentId.FromBlobIdentifier(s_blob);

	[TestMethod]
	public async Task ConcurrentNormalAndForcedReadsReturnConflictingBackendRecordsAsync()
	{
		await using GalileoTelemetryCapture telemetry = new GalileoTelemetryCapture();
		HttpContextAccessor contexts = new HttpContextAccessor();
		DataStoreRequestPolicy policy = new DataStoreRequestPolicy(contexts);
		Mock<IReferencesStore> scylla = new Mock<IReferencesStore>(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new Mock<IReferencesStore>(MockBehavior.Strict);
		GalileoReferencesStore store = new GalileoReferencesStore(scylla.Object, datastore.Object, Settings(true, true),
			NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run, policy);
		RefRecord normal = new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, [4], BlobId.FromBlob([4]), true);
		RefRecord forced = new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, [5], BlobId.FromBlob([5]), false);
		TaskCompletionSource scyllaStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource datastoreStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default))
			.Returns(async () =>
			{
				scyllaStarted.SetResult();
				await datastoreStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
				return normal;
			});
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default))
			.Returns(async () =>
			{
				datastoreStarted.SetResult();
				await scyllaStarted.Task.WaitAsync(TimeSpan.FromSeconds(10));
				return forced;
			});
		await Task.WhenAll(ReadAsync(false, normal), ReadAsync(true, forced));
		Assert.IsFalse(policy.UseDataStore);
		scylla.Verify(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default), Times.Once);
		datastore.Verify(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default), Times.Once);
		scylla.VerifyNoOtherCalls();
		datastore.VerifyNoOtherCalls();
		AssertNoRepair(telemetry, "ref");

		async Task ReadAsync(bool requested, RefRecord expected)
		{
			contexts.HttpContext = new DefaultHttpContext();
			contexts.HttpContext.Request.Headers[CommonHeaders.ForceDataStore] = requested.ToString();
			try
			{
				Assert.AreSame(expected, await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
			}
			finally
			{
				contexts.HttpContext = null;
			}
		}
	}

	[TestMethod]
	public async Task StoppingForcedCidEnumerationDisposesBackendEnumeratorAsync()
	{
		await using GalileoTelemetryCapture telemetry = new GalileoTelemetryCapture();
		Mock<IContentIdStore> scylla = new Mock<IContentIdStore>(MockBehavior.Strict);
		Mock<IContentIdStore> datastore = new Mock<IContentIdStore>(MockBehavior.Strict);
		GalileoContentIdStore store = new GalileoContentIdStore(scylla.Object, datastore.Object, Settings(false, true),
			NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		bool disposed = false;
		bool observed = false;
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, default)).Returns(MappingsAsync());
		await foreach (ContentIdMapping mapping in store.GetContentIdMappingsAsync(s_namespace, s_cid))
		{
			observed = true;
			Assert.AreEqual(s_blob, mapping.ReferencedBlobs.Single());
			break;
		}
		Assert.IsTrue(observed);
		Assert.IsTrue(disposed);
		scylla.VerifyNoOtherCalls();
		AssertNoRepair(telemetry, "cid");

		async IAsyncEnumerable<ContentIdMapping> MappingsAsync()
		{
			try
			{
				await Task.Yield();
				yield return new ContentIdMapping(1, [s_blob]);
				Assert.Fail("The forced path should stream rather than eagerly enumerate candidates.");
			}
			finally
			{
				disposed = true;
			}
		}
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task RefReadsAndMutationsUseOnlyDataStoreAsync(bool writeOnly, bool repair)
	{
		await using GalileoTelemetryCapture telemetry = new GalileoTelemetryCapture();
		Mock<IReferencesStore> scylla = new Mock<IReferencesStore>(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new Mock<IReferencesStore>(MockBehavior.Strict);
		GalileoReferencesStore store = new GalileoReferencesStore(scylla.Object, datastore.Object, Settings(writeOnly, repair),
			NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		CancellationToken token = cancellation.Token;
		byte[] payload = [1, 2, 3];
		RefRecord record = new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, payload, s_blob, false);
		datastore.SetupSequence(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, token))
			.ReturnsAsync(record).ReturnsAsync((RefRecord?)null);
		Assert.AreSame(record, await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, token));
		Assert.IsNull(await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, token));
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_blob, payload, false, true, token)).Returns(Task.CompletedTask);
		await store.PutAsync(s_namespace, s_bucket, s_ref, s_blob, payload, false, true, token);
		datastore.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, token)).ReturnsAsync(RefWriteResult.Complete);
		Assert.IsTrue((await store.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, token)).IsComplete);
		datastore.Setup(s => s.DeleteAsync(s_namespace, s_bucket, s_ref, token)).ReturnsAsync(false);
		Assert.IsFalse(await store.DeleteAsync(s_namespace, s_bucket, s_ref, token));
		datastore.VerifyAll();
		scylla.VerifyNoOtherCalls();
		AssertNoRepair(telemetry, "ref");
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task CidEnumerationAndPutUseOnlyDataStoreAsync(bool writeOnly, bool repair)
	{
		await using GalileoTelemetryCapture telemetry = new GalileoTelemetryCapture();
		Mock<IContentIdStore> scylla = new Mock<IContentIdStore>(MockBehavior.Strict);
		Mock<IContentIdStore> datastore = new Mock<IContentIdStore>(MockBehavior.Strict);
		GalileoContentIdStore store = new GalileoContentIdStore(scylla.Object, datastore.Object, Settings(writeOnly, repair),
			NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		ContentIdMapping mapping = new ContentIdMapping(123, [s_blob]);
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, cancellation.Token)).Returns(new[] { mapping }.ToAsyncEnumerable());
		ContentIdMapping selected = await store.GetContentIdMappingsAsync(s_namespace, s_cid, cancellation.Token).SingleAsync();
		Assert.AreSame(mapping, selected);
		Assert.IsNull(selected.OnResolved);
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, cancellation.Token)).Returns(Array.Empty<ContentIdMapping>().ToAsyncEnumerable());
		Assert.AreEqual(0, await store.GetContentIdMappingsAsync(s_namespace, s_cid, cancellation.Token).CountAsync());
		datastore.Setup(s => s.PutAsync(s_namespace, s_cid, mapping.ReferencedBlobs, 123, 456, cancellation.Token)).Returns(Task.CompletedTask);
		await store.PutAsync(s_namespace, s_cid, mapping.ReferencedBlobs, 123, 456, cancellation.Token);
		datastore.VerifyAll();
		scylla.VerifyNoOtherCalls();
		AssertNoRepair(telemetry, "cid");
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task BlobReadsAndMutationsUseOnlyDataStoreAsync(bool writeOnly, bool repair)
	{
		await using GalileoTelemetryCapture telemetry = new GalileoTelemetryCapture();
		Mock<IBlobIndex> scylla = new Mock<IBlobIndex>(MockBehavior.Strict);
		Mock<IBlobIndex> datastore = new Mock<IBlobIndex>(MockBehavior.Strict);
		GalileoBlobIndex store = new GalileoBlobIndex(scylla.Object, datastore.Object, Settings(writeOnly, repair),
			NullLogger<GalileoBlobIndex>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		using CancellationTokenSource cancellation = new CancellationTokenSource();
		CancellationToken token = cancellation.Token;
		datastore.SetupSequence(s => s.BlobExistsInRegionAsync(s_namespace, s_blob, null, token)).ReturnsAsync(true).ReturnsAsync(false);
		Assert.IsTrue(await store.BlobExistsInRegionAsync(s_namespace, s_blob, cancellationToken: token));
		Assert.IsFalse(await store.BlobExistsInRegionAsync(s_namespace, s_blob, cancellationToken: token));
		datastore.Setup(s => s.AddBlobToIndexAsync(s_namespace, s_blob, 123, null, token)).Returns(Task.CompletedTask);
		await store.AddBlobToIndexAsync(s_namespace, s_blob, 123, cancellationToken: token);
		datastore.Setup(s => s.RemoveBlobFromAllRegionsAsync(s_namespace, s_blob, token)).Returns(Task.CompletedTask);
		await store.RemoveBlobFromAllRegionsAsync(s_namespace, s_blob, token);
		Assert.IsTrue(store.SupportsBlobReferenceTracking);
		datastore.VerifyAll();
		scylla.VerifyNoOtherCalls();
		AssertNoRepair(telemetry, "blob");
	}

	[TestMethod]
	[DataRow("incomplete")]
	[DataRow("unavailable")]
	[DataRow("canceled")]
	public async Task ReadAndWriteFailuresAreNotSwallowedAsync(string failureKind)
	{
		await using GalileoTelemetryCapture telemetry = new GalileoTelemetryCapture();
		Exception failure = failureKind switch
		{
			"incomplete" => new PartitionStateIncompleteException(TableType.Ref, KeyspaceId.FromNamespace(s_namespace), "bucket"),
			"canceled" => new OperationCanceledException(),
			_ => new IOException("Storage unavailable"),
		};
		Mock<IReferencesStore> scyllaRefs = new Mock<IReferencesStore>(MockBehavior.Strict);
		Mock<IReferencesStore> datastoreRefs = new Mock<IReferencesStore>(MockBehavior.Strict);
		GalileoReferencesStore refs = new GalileoReferencesStore(scyllaRefs.Object, datastoreRefs.Object, Settings(false, true),
			NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		datastoreRefs.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default)).ThrowsAsync(failure);
		datastoreRefs.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_blob, It.IsAny<byte[]>(), true, false, default)).ThrowsAsync(failure);
		datastoreRefs.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, default)).ThrowsAsync(failure);
		datastoreRefs.Setup(s => s.DeleteAsync(s_namespace, s_bucket, s_ref, default)).ThrowsAsync(failure);
		await AssertSameFailureAsync(failure, () => refs.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		await AssertSameFailureAsync(failure, () => refs.PutAsync(s_namespace, s_bucket, s_ref, s_blob, [], true));
		await AssertSameFailureAsync(failure, () => refs.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob));
		await AssertSameFailureAsync(failure, () => refs.DeleteAsync(s_namespace, s_bucket, s_ref));

		Mock<IContentIdStore> scyllaCids = new Mock<IContentIdStore>(MockBehavior.Strict);
		Mock<IContentIdStore> datastoreCids = new Mock<IContentIdStore>(MockBehavior.Strict);
		GalileoContentIdStore cids = new GalileoContentIdStore(scyllaCids.Object, datastoreCids.Object, Settings(false, true),
			NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		datastoreCids.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, default)).Returns(FailedEnumerationAsync(failure));
		datastoreCids.Setup(s => s.PutAsync(s_namespace, s_cid, It.IsAny<BlobId[]>(), 1, 2, default)).ThrowsAsync(failure);
		await AssertSameFailureAsync(failure, () => cids.GetContentIdMappingsAsync(s_namespace, s_cid).ToArrayAsync().AsTask());
		await AssertSameFailureAsync(failure, () => cids.PutAsync(s_namespace, s_cid, [s_blob], 1, 2));

		Mock<IBlobIndex> scyllaBlobs = new Mock<IBlobIndex>(MockBehavior.Strict);
		Mock<IBlobIndex> datastoreBlobs = new Mock<IBlobIndex>(MockBehavior.Strict);
		GalileoBlobIndex blobs = new GalileoBlobIndex(scyllaBlobs.Object, datastoreBlobs.Object, Settings(false, true),
			NullLogger<GalileoBlobIndex>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		datastoreBlobs.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_blob, null, default)).ThrowsAsync(failure);
		datastoreBlobs.Setup(s => s.AddBlobToIndexAsync(s_namespace, s_blob, 123, null, default)).ThrowsAsync(failure);
		datastoreBlobs.Setup(s => s.RemoveBlobFromAllRegionsAsync(s_namespace, s_blob, default)).ThrowsAsync(failure);
		await AssertSameFailureAsync(failure, () => blobs.BlobExistsInRegionAsync(s_namespace, s_blob));
		await AssertSameFailureAsync(failure, () => blobs.AddBlobToIndexAsync(s_namespace, s_blob, 123));
		await AssertSameFailureAsync(failure, () => blobs.RemoveBlobFromAllRegionsAsync(s_namespace, s_blob));
		datastoreRefs.VerifyAll();
		datastoreCids.VerifyAll();
		datastoreBlobs.VerifyAll();
		scyllaRefs.VerifyNoOtherCalls();
		scyllaCids.VerifyNoOtherCalls();
		scyllaBlobs.VerifyNoOtherCalls();
		foreach (string kind in new[] { "ref", "cid", "blob" })
		{
			AssertNoRepair(telemetry, kind);
		}
	}

	[TestMethod]
	public async Task RefConflictAndIncompleteFinalizationAreAuthoritativeAsync()
	{
		await using GalileoTelemetryCapture telemetry = new GalileoTelemetryCapture();
		Mock<IReferencesStore> scylla = new Mock<IReferencesStore>(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new Mock<IReferencesStore>(MockBehavior.Strict);
		GalileoReferencesStore store = new GalileoReferencesStore(scylla.Object, datastore.Object, Settings(true, true),
			NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		RefRecord record = new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, [], s_blob, false);
		RefAlreadyExistsException conflict = new RefAlreadyExistsException(s_namespace, s_bucket, s_ref, record);
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_blob, It.IsAny<byte[]>(), true, false, default)).ThrowsAsync(conflict);
		await AssertSameFailureAsync(conflict, () => store.PutAsync(s_namespace, s_bucket, s_ref, s_blob, [], true));
		RefWriteResult incomplete = new RefWriteResult([s_blob]);
		datastore.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, default)).ReturnsAsync(incomplete);
		Assert.AreEqual(incomplete, await store.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob));
		scylla.VerifyNoOtherCalls();
		AssertNoRepair(telemetry, "ref");
	}

	[TestMethod]
	public async Task UnsupportedOperationsKeepOrdinaryBehaviorAsync()
	{
		await using GalileoTelemetryCapture telemetry = new GalileoTelemetryCapture();
		Mock<IReferencesStore> scylla = new Mock<IReferencesStore>(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new Mock<IReferencesStore>(MockBehavior.Strict);
		GalileoReferencesStore refs = new GalileoReferencesStore(scylla.Object, datastore.Object, Settings(false, true),
			NullLogger<GalileoReferencesStore>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		scylla.Setup(store => store.GetNamespacesAsync(default)).Returns(new[] { s_namespace }.ToAsyncEnumerable());
		scylla.Setup(store => store.DeleteBucketAsync(s_namespace, s_bucket, default)).ReturnsAsync(3);
		CollectionAssert.AreEqual(new[] { s_namespace }, await refs.GetNamespacesAsync().ToArrayAsync());
		Assert.AreEqual(3, await refs.DeleteBucketAsync(s_namespace, s_bucket));
		scylla.VerifyAll();
		datastore.VerifyNoOtherCalls();

		Mock<IBlobIndex> scyllaBlobs = new Mock<IBlobIndex>(MockBehavior.Strict);
		Mock<IBlobIndex> datastoreBlobs = new Mock<IBlobIndex>(MockBehavior.Strict);
		GalileoBlobIndex blobs = new GalileoBlobIndex(scyllaBlobs.Object, datastoreBlobs.Object, Settings(false, true),
			NullLogger<GalileoBlobIndex>.Instance, telemetry.Telemetry, telemetry.Run, ForcedPolicy());
		scyllaBlobs.Setup(store => store.RemoveBlobFromRegionAsync(s_namespace, s_blob, "region", default)).Returns(Task.CompletedTask);
		datastoreBlobs.Setup(store => store.RemoveBlobFromRegionAsync(s_namespace, s_blob, "region", default)).Returns(Task.CompletedTask);
		await blobs.RemoveBlobFromRegionAsync(s_namespace, s_blob, "region");
		scyllaBlobs.VerifyAll();
		datastoreBlobs.VerifyAll();
	}

	private static DataStoreRequestPolicy ForcedPolicy()
	{
		DefaultHttpContext context = new DefaultHttpContext();
		context.Request.Headers[CommonHeaders.ForceDataStore] = "true";
		return new DataStoreRequestPolicy(Mock.Of<IHttpContextAccessor>(a => a.HttpContext == context));
	}

	private static IOptionsMonitor<GalileoSettings> Settings(bool writeOnly, bool repair)
		=> Mock.Of<IOptionsMonitor<GalileoSettings>>(s => s.CurrentValue == new GalileoSettings { WriteOnly = writeOnly, Repair = repair });

	private static void AssertNoRepair(GalileoTelemetryCapture telemetry, string kind)
	{
		Assert.AreEqual(0, telemetry.ScheduledCount);
		telemetry.AssertCounts(kind, s_namespace.ToString(), 0, 0, 0, 0);
	}

	private static async Task AssertSameFailureAsync(Exception expected, Func<Task> action)
	{
		Exception actual = await Assert.ThrowsAsync<Exception>(action);
		Assert.AreSame(expected, actual);
	}

	private static async IAsyncEnumerable<ContentIdMapping> FailedEnumerationAsync(Exception failure, [EnumeratorCancellation] CancellationToken cancellationToken = default)
	{
		await Task.Yield();
		cancellationToken.ThrowIfCancellationRequested();
		yield return new ContentIdMapping(1, [s_blob]);
		throw failure;
	}
}
