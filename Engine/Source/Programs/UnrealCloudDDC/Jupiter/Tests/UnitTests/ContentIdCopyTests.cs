// Copyright Epic Games, Inc. All Rights Reserved.

using System;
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
		blobs.Setup(b => b.CopyBlobAsync(s_source, target, It.IsAny<BlobId>(), s_bucket, CancellationToken.None))
			.Callback<NamespaceId, NamespaceId, BlobId, BucketId?, CancellationToken>((_, _, blob, _, _) => copied.Add(blob))
			.Returns(Task.CompletedTask);
		contentIds.Setup(c => c.PutAsync(target, s_contentId, preferred, 10, 10, CancellationToken.None))
			.Callback(() => CollectionAssert.AreEqual(preferred, copied))
			.Returns(Task.CompletedTask);

		await CopyBuildAsync(contentIds.Object, blobs.Object, target);

		CollectionAssert.AreEqual(preferred, copied);
		contentIds.Verify(c => c.PutAsync(target, s_contentId, preferred, 10, 10, CancellationToken.None), Times.Once);
		blobs.Verify(b => b.CopyBlobAsync(s_source, target, unused, s_bucket, CancellationToken.None), Times.Never);
	}

	[TestMethod]
	public async Task PartialCandidateFallsBackWithoutPublishingItAsync()
	{
		BlobId copiedChunk = Id(2), missingChunk = Id(3), available = Id(4), unused = Id(5);
		BlobId[] selected = { available };
		Mock<IContentIdStore> contentIds = Store(new ContentIdMapping(1, new[] { copiedChunk, missingChunk }), new ContentIdMapping(2, selected), new ContentIdMapping(3, new[] { unused }));
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, copiedChunk, s_bucket, CancellationToken.None)).Returns(Task.CompletedTask);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, missingChunk, s_bucket, CancellationToken.None)).ThrowsAsync(new BlobNotFoundException(s_source, missingChunk));
		bool complete = false;
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, available, s_bucket, CancellationToken.None)).Callback(() => complete = true).Returns(Task.CompletedTask);
		contentIds.Setup(c => c.PutAsync(s_target, s_contentId, selected, 2, 2, CancellationToken.None)).Callback(() => Assert.IsTrue(complete)).Returns(Task.CompletedTask);

		await CopyBuildAsync(contentIds.Object, blobs.Object, s_target);

		contentIds.Verify(c => c.PutAsync(s_target, s_contentId, selected, 2, 2, CancellationToken.None), Times.Once);
		blobs.Verify(b => b.CopyBlobAsync(s_source, s_target, unused, s_bucket, CancellationToken.None), Times.Never);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task NoCompleteCandidateFailsWithoutPublishingAsync(bool emptyMappings)
	{
		BlobId available = Id(2), missing = Id(3);
		Mock<IContentIdStore> contentIds = Store(emptyMappings ? Array.Empty<ContentIdMapping>() : new[] { new ContentIdMapping(0, Array.Empty<BlobId>()), new ContentIdMapping(1, new[] { available, missing }) });
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, available, s_bucket, CancellationToken.None)).Returns(Task.CompletedTask);
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, missing, s_bucket, CancellationToken.None)).ThrowsAsync(new BlobNotFoundException(s_source, missing));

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
		blobs.Setup(b => b.CopyBlobAsync(s_source, s_target, first, s_bucket, CancellationToken.None)).ThrowsAsync(failure);

		if (cancelled)
		{
			Assert.AreSame(failure, await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => CopyBuildAsync(contentIds.Object, blobs.Object, s_target)));
		}
		else
		{
			Assert.AreSame(failure, await Assert.ThrowsExactlyAsync<IOException>(() => CopyBuildAsync(contentIds.Object, blobs.Object, s_target)));
		}
		blobs.Verify(b => b.CopyBlobAsync(s_source, s_target, alternative, s_bucket, CancellationToken.None), Times.Never);
		contentIds.Verify(c => c.PutAsync(It.IsAny<NamespaceId>(), It.IsAny<ContentId>(), It.IsAny<BlobId[]>(), It.IsAny<ulong>(), It.IsAny<ulong>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	private static async Task CopyBuildAsync(IContentIdStore contentIds, IBlobService blobs, NamespaceId target)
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
		refs.Setup(r => r.TryGetAsync(s_source, s_bucket, sourceRef, null, false, true, CancellationToken.None))
			.ReturnsAsync(() => ((RefRecord Record, BlobContents? Blob)?)(record, new BlobContents(payloadBytes)));
		refs.Setup(r => r.PutAsync(target, targetBucket, It.IsAny<RefId>(), payloadHash, It.IsAny<CbObject>(), null, false, CancellationToken.None))
			.ReturnsAsync(RefWriteResult.Complete);
		Mock<IReferenceResolver> resolver = new Mock<IReferenceResolver>(MockBehavior.Strict);
		// Deliberately stale resolution: the copy must select candidates from the stored mappings.
		resolver.Setup(r => r.GetAttachmentsAsync(s_source, It.IsAny<CbObject>(), CancellationToken.None))
			.Returns(new[] { AttachmentResolutionItem.Found(new ContentIdAttachment(s_contentId, new[] { Id(9) })) }.ToAsyncEnumerable());
		Mock<INamespacePolicyResolver> policies = new Mock<INamespacePolicyResolver>(MockBehavior.Strict);
		policies.Setup(p => p.GetPoliciesForNs(s_source)).Returns(new NamespacePolicy());
		await using ServiceProvider services = new ServiceCollection().AddSingleton(contentIds).BuildServiceProvider();
		BuildsController controller = new BuildsController(refs.Object, blobs, Mock.Of<IBlockStore>(), builds, Mock.Of<IBlobIndex>(), resolver.Object,
			Mock.Of<IDiagnosticContext>(), null!, null!, null!, policies.Object, Mock.Of<IRequestHelper>(), TracerProvider.Default.GetTracer("copy-tests"),
			NullLogger<BuildsController>.Instance, Mock.Of<IOptionsMonitor<BuildsSettings>>(options => options.CurrentValue == new BuildsSettings()));
		controller.ControllerContext = new ControllerContext { HttpContext = new DefaultHttpContext { RequestServices = services } };

		IActionResult result = await controller.CopyBuildAsync(s_source, s_bucket, sourceId, new CopyBuildRequest { NewNamespace = target, NewBucket = targetBucket });

		Assert.IsInstanceOfType<OkObjectResult>(result);
		List<BuildMetadata> destinations = await builds.ListBuildsAsync(target, targetBucket).ToListAsync();
		Assert.AreEqual(1, destinations.Count);
		Assert.IsTrue(destinations[0].IsFinalized);
	}

	private static Mock<IContentIdStore> Store(params ContentIdMapping[] mappings)
	{
		Mock<IContentIdStore> store = new(MockBehavior.Strict);
		store.Setup(c => c.GetContentIdMappingsAsync(s_source, s_contentId, CancellationToken.None)).Returns(mappings.ToAsyncEnumerable());
		return store;
	}

	private static BlobId Id(byte value) => BlobId.FromBlob(new[] { value });
}
