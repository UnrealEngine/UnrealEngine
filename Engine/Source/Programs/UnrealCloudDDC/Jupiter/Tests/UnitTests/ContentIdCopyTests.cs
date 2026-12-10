// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Controllers;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Http;
using Microsoft.AspNetCore.Mvc;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;
using Serilog;
using ContentHash = Jupiter.Implementation.ContentHash;

namespace Jupiter.Tests.Unit;

[TestClass]
public class ContentIdCopyTests
{
	private static readonly NamespaceId s_source = new("copy-source");
	private static readonly NamespaceId s_target = new("copy-target");
	private static readonly BucketId s_bucket = new("copy-bucket");
	private static readonly ContentId s_contentId = ContentId.FromBlobIdentifier(Id(1));

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task PublishesOnlyCompletePreferredRepresentationAsync(bool sameNamespace)
	{
		NamespaceId target = sameNamespace ? s_source : s_target;
		BlobId[] preferred = { Id(2), Id(3) };
		BlobId unused = Id(4);
		// Enumeration order is not part of the store contract.
		Mock<IContentIdStore> contentIds = Store(new ContentIdMapping(20, new[] { unused }), new ContentIdMapping(10, preferred));
		List<BlobId> copied = new();
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(b => b.CopyBlobAsync(s_source, target, It.IsAny<BlobId>(), s_bucket, It.IsAny<CancellationToken>()))
			.Callback<NamespaceId, NamespaceId, BlobId, BucketId?, CancellationToken>((_, _, blob, _, _) => copied.Add(blob))
			.Returns(Task.CompletedTask);
		contentIds.Setup(c => c.PutAsync(target, s_contentId, preferred, 10, 10, It.IsAny<CancellationToken>()))
			.Callback(() => CollectionAssert.AreEqual(preferred, copied))
			.Returns(Task.CompletedTask);

		await CopyBuildAsync(contentIds.Object, blobs.Object, target);

		CollectionAssert.AreEqual(preferred, copied);
		contentIds.Verify(c => c.PutAsync(target, s_contentId, preferred, 10, 10, It.IsAny<CancellationToken>()), Times.Once);
		blobs.Verify(b => b.CopyBlobAsync(s_source, target, unused, s_bucket, It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	public async Task PartialCandidateFallsBackWithoutPublishingItAsync()
	{
		BlobId copiedChunk = Id(2), missingChunk = Id(3), available = Id(4), unused = Id(5);
		BlobId[] selected = { available };
		Mock<IContentIdStore> contentIds = Store(new ContentIdMapping(1, new[] { copiedChunk, missingChunk }), new ContentIdMapping(2, selected), new ContentIdMapping(3, new[] { unused }));
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, copiedChunk, s_bucket, It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, missingChunk, s_bucket, It.IsAny<CancellationToken>())).ThrowsAsync(new BlobNotFoundException(s_source, missingChunk));
		bool complete = false;
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, available, s_bucket, It.IsAny<CancellationToken>())).Callback(() => complete = true).Returns(Task.CompletedTask);
		contentIds.Setup(c => c.PutAsync(s_target, s_contentId, selected, 2, 2, It.IsAny<CancellationToken>())).Callback(() => Assert.IsTrue(complete)).Returns(Task.CompletedTask);

		await CopyBuildAsync(contentIds.Object, blobs.Object, s_target);

		contentIds.Verify(c => c.PutAsync(s_target, s_contentId, selected, 2, 2, It.IsAny<CancellationToken>()), Times.Once);
		blobs.Verify(b => b.CopyBlobAsync(s_source, s_target, unused, s_bucket, It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task NoCompleteCandidateFailsWithoutPublishingAsync(bool emptyMappings)
	{
		BlobId available = Id(2), missing = Id(3);
		Mock<IContentIdStore> contentIds = Store(emptyMappings ? Array.Empty<ContentIdMapping>() : new[] { new ContentIdMapping(0, Array.Empty<BlobId>()), new ContentIdMapping(1, new[] { available, missing }) });
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, available, s_bucket, It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, missing, s_bucket, It.IsAny<CancellationToken>())).ThrowsAsync(new BlobNotFoundException(s_source, missing));

		ContentIdResolveException exception = await Assert.ThrowsExactlyAsync<ContentIdResolveException>(() => CopyBuildAsync(contentIds.Object, blobs.Object, s_target));

		Assert.AreEqual(s_contentId, exception.ContentId);
		contentIds.Verify(c => c.PutAsync(It.IsAny<NamespaceId>(), It.IsAny<ContentId>(), It.IsAny<BlobId[]>(), It.IsAny<ulong>(), It.IsAny<ulong>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CopyErrorsAndCancellationDoNotTryAlternativesAsync(bool cancelled)
	{
		BlobId first = Id(2), alternative = Id(3);
		Mock<IContentIdStore> contentIds = Store(new ContentIdMapping(1, new[] { first }), new ContentIdMapping(2, new[] { alternative }));
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		Exception failure = cancelled ? new OperationCanceledException() : new IOException("Storage failure");
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, first, s_bucket, It.IsAny<CancellationToken>())).ThrowsAsync(failure);

		if (cancelled)
		{
			Assert.AreSame(failure, await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => CopyBuildAsync(contentIds.Object, blobs.Object, s_target)));
		}
		else
		{
			Assert.AreSame(failure, await Assert.ThrowsExactlyAsync<IOException>(() => CopyBuildAsync(contentIds.Object, blobs.Object, s_target)));
		}
		blobs.Verify(b => b.CopyBlobAsync(s_source, s_target, alternative, s_bucket, It.IsAny<CancellationToken>()), Times.Never);
		contentIds.Verify(c => c.PutAsync(It.IsAny<NamespaceId>(), It.IsAny<ContentId>(), It.IsAny<BlobId[]>(), It.IsAny<ulong>(), It.IsAny<ulong>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false, 1)]
	[DataRow(false, 3)]
	[DataRow(true, 1)]
	[DataRow(true, 3)]
	public async Task AttachmentCopiesRespectConcurrencyLimitAsync(bool repair, int limit)
	{
		BlobId[] hashes = Enumerable.Range(20, 12).Select(value => Id((byte)value)).ToArray();
		AttachmentResolutionItem[] items = hashes.Select(hash => AttachmentResolutionItem.Found(repair
			? new BlobAttachment(hash)
			: new ContentIdAttachment(ContentId.FromBlobIdentifier(hash), new[] { hash }))).ToArray();
		Mock<IContentIdStore> contentIds = new(MockBehavior.Strict);
		contentIds.Setup(c => c.GetContentIdMappingsAsync(s_source, It.IsAny<ContentId>(), It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, CancellationToken token) => new[] { new ContentIdMapping(10, new[] { id.AsBlobIdentifier() }) }.ToAsyncEnumerable());
		ConcurrentDictionary<BlobId, byte> completed = new();
		int published = 0, calls = 0, active = 0;
		contentIds.Setup(c => c.PutAsync(s_target, It.IsAny<ContentId>(), It.IsAny<BlobId[]>(), 10, 10, It.IsAny<CancellationToken>()))
			.Callback((NamespaceId ns, ContentId id, BlobId[] chunks, ulong compressed, ulong raw, CancellationToken token) =>
			{
				Assert.IsTrue(completed.ContainsKey(id.AsBlobIdentifier()));
				Interlocked.Increment(ref published);
			})
			.Returns(Task.CompletedTask);
		TaskCompletionSource saturated = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, It.IsAny<BlobId>(), s_bucket, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, NamespaceId target, BlobId blob, BucketId? bucket, CancellationToken token) =>
			{
				Interlocked.Increment(ref calls);
				int count = Interlocked.Increment(ref active);
				try
				{
					Assert.IsTrue(count <= limit, "Copy concurrency exceeded the configured limit.");
					if (count == limit)
					{
						saturated.TrySetResult();
					}
					await release.Task.WaitAsync(token);
					Assert.IsTrue(completed.TryAdd(blob, 0), "Repeated attachments should share one copy.");
				}
				finally
				{
					Interlocked.Decrement(ref active);
				}
			});

		RefWriteResult Write(int attempt)
		{
			Assert.AreEqual(0, Volatile.Read(ref active));
			if (repair && attempt == 1)
			{
				return new RefWriteResult(hashes.Concat(hashes).Cast<ContentHash>().ToArray());
			}
			Assert.AreEqual(hashes.Length, completed.Count);
			Assert.AreEqual(repair ? 0 : hashes.Length, Volatile.Read(ref published));
			return RefWriteResult.Complete;
		}

		Task copy = CopyBuildAsync(contentIds.Object, blobs.Object, s_target, items.Concat(items).ToArray(), limit: limit, writeResult: Write);
		try
		{
			await saturated.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.AreEqual(limit, Volatile.Read(ref calls));
			Assert.AreEqual(0, Volatile.Read(ref published));
			Assert.IsFalse(copy.IsCompleted);
		}
		finally
		{
			release.TrySetResult();
			await copy;
		}
		Assert.AreEqual(hashes.Length, calls);
		Assert.AreEqual(0, active);
	}

	[TestMethod]
	public async Task AttachmentMetadataCopiesOverlapBeforeFinalizationAsync()
	{
		BlobId[] hashes = Enumerable.Range(20, 6).Select(value => Id((byte)value)).ToArray();
		AttachmentResolutionItem[] items = hashes.Select(hash => AttachmentResolutionItem.Found(new BlobAttachment(hash))).ToArray();
		TaskCompletionSource saturated = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int active = 0, published = 0;
		Mock<IBlockStore> blocks = new(MockBehavior.Strict);
		blocks.Setup(b => b.GetBlockMetadataAsync(s_source, It.IsAny<BlobId>()))
			.Returns(async (NamespaceId ns, BlobId blob) =>
			{
				int count = Interlocked.Increment(ref active);
				try
				{
					Assert.IsTrue(count <= 3);
					if (count == 3)
					{
						saturated.TrySetResult();
					}
					await release.Task;
					return blob;
				}
				finally
				{
					Interlocked.Decrement(ref active);
				}
			});
		ConcurrentDictionary<BlobId, byte> copied = new();
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, It.IsAny<BlobId>(), s_bucket, It.IsAny<CancellationToken>()))
			.Callback((NamespaceId ns, NamespaceId target, BlobId blob, BucketId? bucket, CancellationToken token) => Assert.IsTrue(copied.TryAdd(blob, 0)))
			.Returns(Task.CompletedTask);
		blocks.Setup(b => b.PutBlockMetadataAsync(s_target, It.IsAny<BlobId>(), It.IsAny<BlobId>()))
			.Callback((NamespaceId ns, BlobId blob, BlobId metadata) =>
			{
				Assert.IsTrue(copied.ContainsKey(metadata));
				Interlocked.Increment(ref published);
			})
			.Returns(Task.CompletedTask);
		Task copy = CopyBuildAsync(Store().Object, blobs.Object, s_target, items, blocks.Object, limit: 3, writeResult: _ =>
		{
			Assert.AreEqual(hashes.Length, Volatile.Read(ref published));
			return RefWriteResult.Complete;
		});
		try
		{
			await saturated.Task.WaitAsync(TimeSpan.FromSeconds(10));
			Assert.IsFalse(copy.IsCompleted);
		}
		finally
		{
			release.TrySetResult();
			await copy;
		}
		Assert.AreEqual(0, active);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task AttachmentCopyFailureOrCancellationDrainsWorkersAsync(bool cancel)
	{
		BlobId[] hashes = { Id(20), Id(21) };
		AttachmentResolutionItem[] items = hashes.Select(hash => AttachmentResolutionItem.Found(new ContentIdAttachment(ContentId.FromBlobIdentifier(hash), new[] { hash }))).ToArray();
		Mock<IContentIdStore> contentIds = new(MockBehavior.Strict);
		contentIds.Setup(c => c.GetContentIdMappingsAsync(s_source, It.IsAny<ContentId>(), It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, CancellationToken token) => new[] { new ContentIdMapping(10, new[] { id.AsBlobIdentifier() }) }.ToAsyncEnumerable());
		TaskCompletionSource saturated = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource fail = new(TaskCreationOptions.RunContinuationsAsynchronously);
		IOException failure = new("Copy failed");
		int active = 0, writes = 0;
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, It.IsAny<BlobId>(), s_bucket, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, NamespaceId target, BlobId blob, BucketId? bucket, CancellationToken token) =>
			{
				if (Interlocked.Increment(ref active) == 2)
				{
					saturated.TrySetResult();
				}
				try
				{
					if (blob.Equals(hashes[0]))
					{
						await fail.Task.WaitAsync(token);
						throw failure;
					}
					await Task.Delay(Timeout.InfiniteTimeSpan, token);
				}
				finally
				{
					Interlocked.Decrement(ref active);
				}
			});
		using CancellationTokenSource cancellation = new();
		Task copy = CopyBuildAsync(contentIds.Object, blobs.Object, s_target, items, limit: 2, writeResult: _ =>
		{
			Interlocked.Increment(ref writes);
			return RefWriteResult.Complete;
		}, cancellationToken: cancellation.Token);
		try
		{
			await saturated.Task.WaitAsync(TimeSpan.FromSeconds(10));
			if (cancel)
			{
				await cancellation.CancelAsync();
				await Assert.ThrowsAsync<OperationCanceledException>(() => copy.WaitAsync(TimeSpan.FromSeconds(10)));
			}
			else
			{
				fail.TrySetResult();
				Assert.AreSame(failure, await Assert.ThrowsExactlyAsync<IOException>(() => copy.WaitAsync(TimeSpan.FromSeconds(10))));
			}
			Assert.AreEqual(0, Volatile.Read(ref active));
			Assert.AreEqual(0, Volatile.Read(ref writes));
		}
		finally
		{
			await cancellation.CancelAsync();
			try
			{
				await copy;
			}
			catch (IOException)
			{
			}
			catch (OperationCanceledException)
			{
			}
		}
	}

	private static async Task CopyBuildAsync(IContentIdStore contentIds, IBlobService blobs, NamespaceId target,
		IReadOnlyList<AttachmentResolutionItem>? items = null, IBlockStore? blocks = null, int limit = 16,
		Func<int, RefWriteResult>? writeResult = null, CancellationToken cancellationToken = default)
	{
		CbObjectId sourceId = CbObjectId.NewObjectId();
		BucketId targetBucket = new BucketId("copy-target-bucket");
		MemoryBuildStore builds = new MemoryBuildStore();
		CbObject build = CbObject.Build(writer =>
		{
			writer.WriteString("name", "copy");
			writer.WriteString("project", "project");
			writer.WriteString("branch", "main");
			writer.WriteString("baselineBranch", "main");
			writer.WriteString("platform", "platform");
		});
		await builds.PutBuildAsync(s_source, s_bucket, sourceId, build, 3600);
		await builds.PutBuildAppendixAsync(s_source, s_bucket, sourceId, "content", 3600);
		await builds.FinalizeBuildAsync(s_source, s_bucket, sourceId, 3600);
		CbObject payload = CbObject.Build(writer => writer.WriteBinaryAttachment("content", s_contentId.AsIoHash()));
		byte[] payloadBytes = payload.GetView().ToArray();
		BlobId payloadHash = BlobId.FromBlob(payloadBytes);
		RefId sourceRef = RefId.FromName($"{sourceId}/appendix/content");
		RefRecord record = new RefRecord(s_source, s_bucket, sourceRef, DateTime.UtcNow, payloadBytes, payloadHash, true);
		Mock<IRefService> refs = new Mock<IRefService>(MockBehavior.Strict);
		refs.Setup(r => r.TryGetAsync(s_source, s_bucket, sourceRef, null, false, true, It.IsAny<CancellationToken>()))
			.ReturnsAsync(() => ((RefRecord Record, BlobContents? Blob)?)(record, new BlobContents(payloadBytes)));
		int writes = 0;
		refs.Setup(r => r.PutAsync(target, targetBucket, It.IsAny<RefId>(), payloadHash, It.IsAny<CbObject>(), null, false, It.IsAny<CancellationToken>()))
			.Returns(() => Task.FromResult(writeResult?.Invoke(++writes) ?? RefWriteResult.Complete));
		Mock<IReferenceResolver> resolver = new Mock<IReferenceResolver>(MockBehavior.Strict);
		// Deliberately stale resolution: the copy must select candidates from the stored mappings.
		resolver.Setup(r => r.GetAttachmentsAsync(s_source, It.IsAny<CbObject>(), It.IsAny<CancellationToken>()))
			.Returns((items ?? new[] { AttachmentResolutionItem.Found(new ContentIdAttachment(s_contentId, new[] { Id(9) })) }).ToAsyncEnumerable());
		Mock<INamespacePolicyResolver> policies = new Mock<INamespacePolicyResolver>(MockBehavior.Strict);
		policies.Setup(p => p.GetPoliciesForNs(s_source)).Returns(new NamespacePolicy());
		await using ServiceProvider services = new ServiceCollection().AddSingleton(contentIds).BuildServiceProvider();
		BuildsController controller = new BuildsController(refs.Object, blobs, blocks ?? Mock.Of<IBlockStore>(), builds, Mock.Of<IBlobIndex>(), resolver.Object,
			Mock.Of<IDiagnosticContext>(), null!, null!, null!, policies.Object, Mock.Of<IRequestHelper>(), TracerProvider.Default.GetTracer("copy-tests"),
			NullLogger<BuildsController>.Instance, Mock.Of<IOptionsMonitor<BuildsSettings>>(options => options.CurrentValue == new BuildsSettings { MaxConcurrentQueriesPerRequest = limit }));
		controller.ControllerContext = new ControllerContext { HttpContext = new DefaultHttpContext { RequestServices = services, RequestAborted = cancellationToken } };

		IActionResult result = await controller.CopyBuildAsync(s_source, s_bucket, sourceId, new CopyBuildRequest { NewNamespace = target, NewBucket = targetBucket });

		Assert.IsInstanceOfType<OkObjectResult>(result);
		List<BuildMetadata> destinations = await builds.ListBuildsAsync(target, targetBucket).ToListAsync(cancellationToken);
		Assert.AreEqual(1, destinations.Count);
		Assert.IsTrue(destinations[0].IsFinalized);
	}

	private static Mock<IContentIdStore> Store(params ContentIdMapping[] mappings)
	{
		Mock<IContentIdStore> store = new(MockBehavior.Strict);
		store.Setup(c => c.GetContentIdMappingsAsync(s_source, s_contentId, It.IsAny<CancellationToken>())).Returns(mappings.ToAsyncEnumerable());
		return store;
	}

	private static BlobId Id(byte value) => BlobId.FromBlob(new[] { value });
}
