// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Jupiter.Implementation.Objects;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreOnlyMetadataCacheTests
{
	private static readonly NamespaceId s_namespace = new NamespaceId("metadata-cache-isolation");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_ref = RefId.FromName("record");
	private static readonly BlobId s_normalBlob = BlobId.FromBlob([1]);
	private static readonly BlobId s_forcedBlob = BlobId.FromBlob([2]);
	private static readonly ContentId s_cid = ContentId.FromBlobIdentifier(s_normalBlob);
	private static readonly Tracer s_tracer = TracerProvider.Default.GetTracer("metadata-cache-isolation");

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ForcedRefOperationsLeaveWarmNormalCacheUntouchedAsync(bool failWrites)
	{
		DefaultHttpContext context = new DefaultHttpContext();
		DataStoreRequestPolicy policy = Policy(context);
		Mock<IReferencesStore> underlying = new Mock<IReferencesStore>(MockBehavior.Strict);
		MemoryCachedReferencesStore cache = new MemoryCachedReferencesStore(underlying.Object, Options(new MemoryCacheReferencesSettings()), s_tracer, policy);
		RefRecord normal = Record(s_normalBlob, true);
		RefRecord forced = Record(s_forcedBlob, false);
		underlying.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default)).ReturnsAsync(normal);
		Assert.AreEqual(s_normalBlob, (await ReadAsync())!.BlobIdentifier);
		context.Request.Headers[CommonHeaders.ForceDataStore] = "true";
		underlying.SetupSequence(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, default))
			.ReturnsAsync(forced).ReturnsAsync((RefRecord?)null);
		Assert.AreSame(forced, await ReadAsync());
		Assert.IsNull(await ReadAsync());
		underlying.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_forcedBlob, It.IsAny<byte[]>(), true, false, default))
			.Returns(failWrites ? Task.FromException(new IOException("Put failed")) : Task.CompletedTask);
		underlying.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_forcedBlob, default))
			.Returns(failWrites ? Task.FromException<RefWriteResult>(new IOException("Finalize failed")) : Task.FromResult(RefWriteResult.Complete));
		underlying.Setup(s => s.DeleteAsync(s_namespace, s_bucket, s_ref, default))
			.Returns(failWrites ? Task.FromException<bool>(new IOException("Delete failed")) : Task.FromResult(true));
		await CheckMutationAsync(() => cache.PutAsync(s_namespace, s_bucket, s_ref, s_forcedBlob, [], true), failWrites);
		await CheckMutationAsync(() => cache.FinalizeAsync(s_namespace, s_bucket, s_ref, s_forcedBlob, default), failWrites);
		await CheckMutationAsync(() => cache.DeleteAsync(s_namespace, s_bucket, s_ref, default), failWrites);
		underlying.Verify(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default), Times.Once);
		underlying.VerifyAll();

		Task<RefRecord?> ReadAsync() => cache.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, default);

		async Task CheckMutationAsync(Func<Task> mutation, bool shouldFail)
		{
			context.Request.Headers[CommonHeaders.ForceDataStore] = "true";
			if (shouldFail)
			{
				await Assert.ThrowsExactlyAsync<IOException>(mutation);
			}
			else
			{
				await mutation();
			}
			context.Request.Headers.Remove(CommonHeaders.ForceDataStore);
			Assert.AreEqual(s_normalBlob, (await ReadAsync())!.BlobIdentifier);
		}
	}

	[TestMethod]
	public async Task ForcedFinalizeDoesNotFinalizeAnUnfinalizedCacheEntryAsync()
	{
		DefaultHttpContext context = new DefaultHttpContext();
		Mock<IReferencesStore> underlying = new Mock<IReferencesStore>(MockBehavior.Strict);
		MemoryCachedReferencesStore cache = new MemoryCachedReferencesStore(underlying.Object, Options(new MemoryCacheReferencesSettings()), s_tracer, Policy(context));
		RefRecord unfinalized = Record(s_normalBlob, false);
		underlying.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default)).ReturnsAsync(unfinalized);
		Assert.IsFalse((await ReadAsync())!.IsFinalized);
		context.Request.Headers[CommonHeaders.ForceDataStore] = "true";
		underlying.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_normalBlob, default)).ReturnsAsync(RefWriteResult.Complete);
		await cache.FinalizeAsync(s_namespace, s_bucket, s_ref, s_normalBlob, default);
		context.Request.Headers.Remove(CommonHeaders.ForceDataStore);
		Assert.IsFalse((await ReadAsync())!.IsFinalized);
		underlying.Verify(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default), Times.Exactly(2));

		Task<RefRecord?> ReadAsync() => cache.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default);
	}

	[TestMethod]
	public async Task ForcedRefReadAndPendingPutDoNotPopulateEmptyCacheAsync()
	{
		DefaultHttpContext context = new DefaultHttpContext();
		context.Request.Headers[CommonHeaders.ForceDataStore] = "true";
		Mock<IReferencesStore> underlying = new Mock<IReferencesStore>(MockBehavior.Strict);
		MemoryCachedReferencesStore cache = new MemoryCachedReferencesStore(underlying.Object, Options(new MemoryCacheReferencesSettings()), s_tracer, Policy(context));
		underlying.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default)).ReturnsAsync(Record(s_forcedBlob, true));
		await cache.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default);
		TaskCompletionSource putCompletion = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		underlying.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_forcedBlob, It.IsAny<byte[]>(), true, false, default)).Returns(putCompletion.Task);
		Task put = cache.PutAsync(s_namespace, s_bucket, s_ref, s_forcedBlob, [], true);
		try
		{
			Assert.IsFalse(put.IsCompleted);
			context.Request.Headers.Remove(CommonHeaders.ForceDataStore);
			underlying.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default)).ReturnsAsync((RefRecord?)null);
			Assert.IsNull(await cache.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, default));
		}
		finally
		{
			putCompletion.SetResult();
			await put;
		}
		underlying.VerifyAll();
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ForcedCidReadsAndWritesNeitherUseNorInvalidateNormalCacheAsync(bool failWrite)
	{
		DefaultHttpContext context = new DefaultHttpContext();
		Mock<IContentIdStore> underlying = new Mock<IContentIdStore>(MockBehavior.Strict);
		MemoryCachedContentIdStore cache = new MemoryCachedContentIdStore(underlying.Object, Options(new MemoryCacheContentIdSettings()), Policy(context));
		underlying.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, default))
			.Returns(new[] { new ContentIdMapping(1, [s_normalBlob]) }.ToAsyncEnumerable());
		Assert.AreEqual(s_normalBlob, (await cache.GetContentIdMappingsAsync(s_namespace, s_cid, default).SingleAsync()).ReferencedBlobs.Single());
		context.Request.Headers[CommonHeaders.ForceDataStore] = "true";
		underlying.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, default))
			.Returns(new[] { new ContentIdMapping(2, [s_forcedBlob]) }.ToAsyncEnumerable());
		Assert.AreEqual(s_forcedBlob, (await cache.GetContentIdMappingsAsync(s_namespace, s_cid, default).SingleAsync()).ReferencedBlobs.Single());
		underlying.Setup(s => s.PutAsync(s_namespace, s_cid, It.IsAny<BlobId[]>(), 1, 2, default))
			.Returns(failWrite ? Task.FromException(new IOException("CID Put failed")) : Task.CompletedTask);
		if (failWrite)
		{
			await Assert.ThrowsExactlyAsync<IOException>(() => cache.PutAsync(s_namespace, s_cid, [s_forcedBlob], 1, 2, default));
		}
		else
		{
			await cache.PutAsync(s_namespace, s_cid, [s_forcedBlob], 1, 2, default);
		}
		context.Request.Headers.Remove(CommonHeaders.ForceDataStore);
		Assert.AreEqual(s_normalBlob, (await cache.GetContentIdMappingsAsync(s_namespace, s_cid, default).SingleAsync()).ReferencedBlobs.Single());
		underlying.Verify(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, default), Times.Exactly(2));
	}

	[TestMethod]
	public async Task ForcedCidReadDoesNotPopulateEmptyCacheAsync()
	{
		DefaultHttpContext context = new DefaultHttpContext();
		context.Request.Headers[CommonHeaders.ForceDataStore] = "true";
		Mock<IContentIdStore> underlying = new Mock<IContentIdStore>(MockBehavior.Strict);
		MemoryCachedContentIdStore cache = new MemoryCachedContentIdStore(underlying.Object, Options(new MemoryCacheContentIdSettings()), Policy(context));
		underlying.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, default))
			.Returns(new[] { new ContentIdMapping(2, [s_forcedBlob]) }.ToAsyncEnumerable());
		Assert.AreEqual(1, await cache.GetContentIdMappingsAsync(s_namespace, s_cid, default).CountAsync());
		context.Request.Headers.Remove(CommonHeaders.ForceDataStore);
		underlying.Setup(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, default)).Returns(Array.Empty<ContentIdMapping>().ToAsyncEnumerable());
		Assert.AreEqual(0, await cache.GetContentIdMappingsAsync(s_namespace, s_cid, default).CountAsync());
		underlying.Verify(s => s.GetContentIdMappingsAsync(s_namespace, s_cid, default), Times.Exactly(2));
	}

	private static RefRecord Record(BlobId blob, bool finalized) => new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, [], blob, finalized);
	private static DataStoreRequestPolicy Policy(HttpContext context) => new DataStoreRequestPolicy(Mock.Of<IHttpContextAccessor>(a => a.HttpContext == context));
	private static IOptionsMonitor<T> Options<T>(T settings) where T : class => Mock.Of<IOptionsMonitor<T>>(o => o.CurrentValue == settings);
}
