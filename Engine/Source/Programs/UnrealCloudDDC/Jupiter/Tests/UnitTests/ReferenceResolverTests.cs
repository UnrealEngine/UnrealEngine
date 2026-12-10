// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Runtime.ExceptionServices;
using System.Threading;
using System.Threading.Tasks;
using Cassandra;
using Cassandra.Mapping;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Implementation;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests.Unit;

[TestClass]
[DoNotParallelize]
public class ReferenceResolverTests
{
	private static readonly NamespaceId s_ns = new("resolver-results");
	private static readonly Tracer s_tracer = TracerProvider.Default.GetTracer("resolver-results");
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MixedMissingDependenciesRetainBothKindsAndTraversalPrecedenceAsync(bool v2)
	{
		BlobId found = Id(1), rawMissing = Id(2), mappedMissing = Id(3), childMissing = Id(4);
		ContentId contentId = ContentId.FromBlobIdentifier(Id(5));
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, found, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		blobs.Setup(b => b.GetObjectAsync(s_ns, childMissing, null, false, true, null, false, It.IsAny<CancellationToken>())).ThrowsAsync(new BlobNotFoundException(s_ns, childMissing));
		Mock<IContentIdResolver> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>())).ReturnsAsync(new[] { mappedMissing });
		ReferenceResolver resolver = Resolver(blobs.Object, contentIds.Object, v2);
		CbObject payload = Payload(new[] { found, rawMissing, contentId.AsBlobIdentifier() }, new[] { childMissing });
		using ResolutionExceptionCounter counter = new(childMissing);
		ReferenceResolutionResult result = await resolver.ResolveReferencesToListAsync(s_ns, payload);
		CollectionAssert.AreEqual(new[] { found }, result.Blobs.ToArray());
		CollectionAssert.AreEqual(new[] { contentId }, result.Summary.MissingContentIds.ToArray());
		CollectionAssert.AreEquivalent(new[] { rawMissing, childMissing }, result.Summary.MissingValidationBlobs.ToArray());
		CollectionAssert.AreEqual(new[] { childMissing }, result.Summary.MissingTraversalBlobs.ToArray());
		CollectionAssert.AreEqual(new ContentHash[] { childMissing }, result.Summary.ToWriteResult().Needs);
		Assert.IsFalse(result.Summary.IsComplete);
		Assert.IsFalse(result.Summary.ReportsMissingContentIds);
		Assert.AreEqual(0, counter.Count);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ValidationKeepsOriginalContentHashAndDoesNotMaskRawMissAsync(bool v2)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId mapped = Id(2), raw = Id(3);
		Mock<IContentIdResolver> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>())).ReturnsAsync(new[] { mapped });
		ReferenceResolver resolver = Resolver(Blobs().Object, contentIds.Object, v2);
		ReferenceResolutionSummary result = await resolver.ValidateReferencesAsync(s_ns, Payload(new[] { contentId.AsBlobIdentifier(), raw }));
		Assert.IsTrue(result.ReportsMissingContentIds);
		CollectionAssert.AreEqual(new ContentHash[] { contentId }, result.ToWriteResult().Needs);
		CollectionAssert.AreEqual(new[] { raw }, result.MissingValidationBlobs.ToArray());
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task EmptyAndRawFallbackResultsAreCompleteAsync(bool v2)
	{
		BlobId raw = Id(1);
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, raw, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		ReferenceResolver resolver = Resolver(blobs.Object, ContentIds().Object, v2);
		ReferenceResolutionResult empty = await resolver.ResolveReferencesToListAsync(s_ns, CbObject.Empty);
		Assert.IsTrue(empty.Summary.IsComplete);
		Assert.AreEqual(0, empty.Blobs.Count);
		ReferenceResolutionResult fallback = await resolver.ResolveReferencesToListAsync(s_ns, Payload(new[] { raw, raw }));
		Assert.IsTrue(fallback.Summary.IsComplete);
		CollectionAssert.AreEqual(new[] { raw, raw }, fallback.Blobs.ToArray());
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ConcurrentChildReadsPreserveEveryChildAndDisposeContentsAsync(bool v2)
	{
		BlobId binary = Id(200);
		BlobId[] children = Enumerable.Range(1, 96).Select(Id).ToArray();
		byte[] childBytes = Payload(new[] { binary, binary }).GetView().ToArray();
		ConcurrentBag<BlobContents> contents = new();
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, It.IsAny<BlobId>(), null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		blobs.Setup(b => b.GetObjectAsync(s_ns, It.IsAny<BlobId>(), null, false, true, null, false, It.IsAny<CancellationToken>()))
			.Returns(async () =>
			{
				await Task.Yield();
				BlobContents result = new(childBytes);
				contents.Add(result);
				return result;
			});
		ReferenceResolver resolver = Resolver(blobs.Object, ContentIds().Object, v2);
		ReferenceResolutionResult resolution = await resolver.ResolveReferencesToListAsync(s_ns, Payload(Array.Empty<BlobId>(), children));
		Assert.IsTrue(resolution.Summary.IsComplete);
		Assert.AreEqual(children.Length * 3, resolution.Blobs.Count);
		Assert.AreEqual(children.Length * 2, resolution.Blobs.Count(b => b.Equals(binary)));
		Assert.AreEqual(children.Length, contents.Count);
		foreach (BlobContents content in contents)
		{
			Assert.ThrowsExactly<ObjectDisposedException>(() => _ = content.Stream);
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task EarlyDisposalStopsPendingReadsAndDoesNotBufferWholeGraphAsync(bool v2)
	{
		BlobId first = Id(1);
		int active = 0;
		Mock<IContentIdResolver> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, It.IsAny<ContentId>(), false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, ContentId id, bool mustBeContentId, Func<BlobId, CancellationToken, Task<bool>>? blobExists, CancellationToken token) =>
			{
				if (id.AsBlobIdentifier().Equals(first))
				{
					return new[] { first };
				}
				Interlocked.Increment(ref active);
				try
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, token);
					return null;
				}
				finally
				{
					Interlocked.Decrement(ref active);
				}
			});
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, first, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		ReferenceResolver resolver = Resolver(blobs.Object, contentIds.Object, v2, chunkSize: 1);
		BlobId[] dependencies = Enumerable.Range(1, 96).Select(Id).ToArray();
		if (!v2)
		{
			// Start 63 delayed reads before the first synchronous result in the old traversal.
			(dependencies[0], dependencies[63]) = (dependencies[63], dependencies[0]);
		}
		using CancellationTokenSource timeout = new(s_timeout);
		await using (IAsyncEnumerator<ReferenceResolutionItem> iterator = resolver.ResolveReferencesAsync(s_ns, Payload(dependencies), timeout.Token).GetAsyncEnumerator())
		{
			Assert.IsTrue(await iterator.MoveNextAsync());
			Assert.AreEqual(ReferenceResolutionKind.FoundBlob, iterator.Current.Kind);
			Assert.AreEqual(first, iterator.Current.Blob);
			Assert.AreEqual(v2 ? 0 : 63, active);
		}
		Assert.AreEqual(0, active);
		Assert.IsFalse(timeout.IsCancellationRequested);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CancellationAndStorageFailuresRemainExceptionalAsync(bool v2)
	{
		Mock<IBlobService> blobs = Blobs();
		BlobId broken = Id(2);
		InvalidOperationException failure = new("storage unavailable");
		blobs.Setup(b => b.ExistsAsync(s_ns, broken, null, false, It.IsAny<CancellationToken>())).ThrowsAsync(failure);
		ReferenceResolver resolver = Resolver(blobs.Object, ContentIds().Object, v2, chunkSize: 1);
		InvalidOperationException observed = await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => resolver.ValidateReferencesAsync(s_ns, Payload(new[] { Id(1), broken })));
		Assert.AreSame(failure, observed);
		using CancellationTokenSource cancellation = new();
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => resolver.ValidateReferencesAsync(s_ns, CbObject.Empty, cancellation.Token));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ContentResolutionFailureNeverEmitsNullIdentifierAsync(bool v2)
	{
		BlobId binary = Id(1);
		Mock<IContentIdResolver> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, It.IsAny<ContentId>(), false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>())).ThrowsAsync(new InvalidContentIdException(ContentId.FromBlobIdentifier(binary)));
		ReferenceResolver resolver = Resolver(Blobs().Object, contentIds.Object, v2);
		ReferenceResolutionResult result = await resolver.ResolveReferencesToListAsync(s_ns, Payload(new[] { binary }));
		CollectionAssert.AreEqual(new ContentHash[] { binary }, result.Summary.ToWriteResult().Needs);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task ChildContentsAreDisposedAfterReadFailureOrCancellationAsync(bool v2, bool cancel)
	{
		await using ControlledReadStream stream = new();
		await using BlobContents contents = new(stream, 1);
		BlobId child = Id(1);
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.GetObjectAsync(s_ns, child, null, false, true, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(contents);
		ReferenceResolver resolver = Resolver(blobs.Object, ContentIds().Object, v2);
		using CancellationTokenSource cancellation = new(s_timeout);
		Task<ReferenceResolutionSummary> resolution = resolver.ValidateReferencesAsync(s_ns, Payload(Array.Empty<BlobId>(), new[] { child }), cancellation.Token);
		try
		{
			await stream.Entered.Task.WaitAsync(s_timeout);
			Assert.IsFalse(stream.IsDisposed);
			if (cancel)
			{
				await cancellation.CancelAsync();
				await Assert.ThrowsAsync<OperationCanceledException>(() => resolution);
			}
			else
			{
				stream.Release.TrySetResult();
				await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => resolution);
			}
			Assert.IsTrue(stream.IsDisposed);
			Assert.ThrowsExactly<ObjectDisposedException>(() => _ = contents.Stream);
		}
		finally
		{
			stream.Release.TrySetResult();
		}
	}

	[TestMethod]
	[DataRow(false, 1)]
	[DataRow(false, 3)]
	[DataRow(false, 8)]
	[DataRow(true, 1)]
	[DataRow(true, 3)]
	[DataRow(true, 8)]
	public async Task FinalValidationOverlapsWithoutExceedingLimitAsync(bool v2, int limit)
	{
		TaskCompletionSource saturated = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int active = 0, calls = 0, maximum = 0;
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, It.IsAny<BlobId>(), null, false, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, BlobId blob, List<string>? layers, bool ignoreRemote, CancellationToken token) =>
			{
				int count = Interlocked.Increment(ref active);
				Interlocked.Increment(ref calls);
				int previous;
				do
				{
					previous = Volatile.Read(ref maximum);
				}
				while (count > previous && Interlocked.CompareExchange(ref maximum, count, previous) != previous);
				if (count == limit)
				{
					saturated.TrySetResult();
				}
				try
				{
					await release.Task.WaitAsync(token);
					return true;
				}
				finally
				{
					Interlocked.Decrement(ref active);
				}
			});
		blobs.Setup(b => b.GetObjectAsync(s_ns, It.IsAny<BlobId>(), null, false, true, null, false, It.IsAny<CancellationToken>()))
			.Returns(() => Task.FromResult(new BlobContents(CbObject.Empty.GetView().ToArray())));
		Mock<IContentIdStore> contentIds = new();
		contentIds.Setup(c => c.GetContentIdMappingsAsync(s_ns, It.IsAny<ContentId>(), It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, CancellationToken token) =>
				new[] { new ContentIdMapping(1, new[] { id.AsBlobIdentifier(), Id(200) }) }.ToAsyncEnumerable());
		ReferenceResolver resolver = Resolver(blobs.Object, new ContentIdResolver(contentIds.Object, blobs.Object), v2, maxConcurrentBlobChecks: limit);
		using CancellationTokenSource timeout = new(s_timeout);
		Task<ReferenceResolutionResult> resolution = resolver.ResolveReferencesToListAsync(s_ns, Payload(Enumerable.Range(1, 96).Select(Id).ToArray(), new[] { Id(100) }), timeout.Token);
		try
		{
			await saturated.Task.WaitAsync(s_timeout);
			Assert.AreEqual(limit, Volatile.Read(ref active));
			Assert.IsFalse(resolution.IsCompleted);
		}
		finally
		{
			release.TrySetResult();
		}
		ReferenceResolutionResult result = await resolution;
		Assert.IsTrue(result.Summary.IsComplete);
		Assert.AreEqual(193, result.Blobs.Count);
		Assert.AreEqual(98, calls); // 96 distinct mapped blobs, one shared chunk, and one object attachment.
		Assert.AreEqual(limit, maximum);
		Assert.AreEqual(0, active);
		Assert.IsFalse(timeout.IsCancellationRequested);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MissingChunkDoesNotEmitPartOfContentIdAsync(bool v2)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId present = Id(2), missing = Id(3), uncheckedBlob = Id(4);
		Mock<IContentIdResolver> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>())).ReturnsAsync(new[] { present, missing, uncheckedBlob });
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, present, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		ReferenceResolver resolver = Resolver(blobs.Object, contentIds.Object, v2);
		ReferenceResolutionResult result = await resolver.ResolveReferencesToListAsync(s_ns, Payload(new[] { contentId.AsBlobIdentifier(), present }));
		CollectionAssert.AreEqual(new[] { present }, result.Blobs.ToArray());
		CollectionAssert.AreEqual(new[] { contentId }, result.Summary.MissingContentIds.ToArray());
		Assert.AreEqual(0, result.Summary.MissingValidationBlobs.Count);
		blobs.Verify(b => b.ExistsAsync(s_ns, uncheckedBlob, null, false, It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MetadataTraversalDoesNotValidateBlobsAsync(bool v2)
	{
		Mock<IBlobService> blobs = Blobs();
		ReferenceResolver resolver = Resolver(blobs.Object, ContentIds().Object, v2);
		int attachments = 0;
		await foreach (AttachmentResolutionItem item in resolver.GetAttachmentsAsync(s_ns, Payload(new[] { Id(1), Id(2) }), CancellationToken.None))
		{
			Assert.IsFalse(item.IsMissing);
			attachments++;
		}
		Assert.AreEqual(2, attachments);
		blobs.Verify(b => b.ExistsAsync(It.IsAny<NamespaceId>(), It.IsAny<BlobId>(), It.IsAny<List<string>?>(), It.IsAny<bool>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task ConcurrentValidationDrainsOnCancellationOrFailureAsync(bool v2, bool cancel)
	{
		const int Limit = 3;
		TaskCompletionSource saturated = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource fail = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int active = 0;
		InvalidOperationException failure = new("availability lookup failed");
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, It.IsAny<BlobId>(), null, false, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, BlobId blob, List<string>? layers, bool ignoreRemote, CancellationToken token) =>
			{
				if (Interlocked.Increment(ref active) == Limit)
				{
					saturated.TrySetResult();
				}
				try
				{
					if (blob.Equals(Id(1)))
					{
						await fail.Task.WaitAsync(token);
						throw failure;
					}
					await Task.Delay(Timeout.InfiniteTimeSpan, token);
					return true;
				}
				finally
				{
					Interlocked.Decrement(ref active);
				}
			});
		ReferenceResolver resolver = Resolver(blobs.Object, ContentIds().Object, v2, maxConcurrentBlobChecks: Limit);
		using CancellationTokenSource cancellation = new(s_timeout);
		Task<ReferenceResolutionSummary> resolution = resolver.ValidateReferencesAsync(s_ns, Payload(Enumerable.Range(1, 96).Select(Id).ToArray()), cancellation.Token);
		await saturated.Task.WaitAsync(s_timeout);
		if (cancel)
		{
			await cancellation.CancelAsync();
			await Assert.ThrowsAsync<OperationCanceledException>(() => resolution);
		}
		else
		{
			fail.TrySetResult();
			InvalidOperationException observed = await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => resolution);
			Assert.AreSame(failure, observed);
			Assert.IsFalse(cancellation.IsCancellationRequested);
		}
		Assert.AreEqual(0, active);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task EarlyDisposalDrainsPendingValidationAsync(bool v2)
	{
		const int Limit = 3;
		TaskCompletionSource saturated = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int active = 0, calls = 0;
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, It.IsAny<BlobId>(), null, false, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, BlobId blob, List<string>? layers, bool ignoreRemote, CancellationToken token) =>
			{
				Interlocked.Increment(ref calls);
				if (Interlocked.Increment(ref active) == Limit)
				{
					saturated.TrySetResult();
				}
				try
				{
					await release.Task.WaitAsync(token);
					if (!v2 && !blob.Equals(Id(1)))
					{
						await Task.Delay(Timeout.InfiniteTimeSpan, token);
					}
					return true;
				}
				finally
				{
					Interlocked.Decrement(ref active);
				}
			});
		ReferenceResolver resolver = Resolver(blobs.Object, ContentIds().Object, v2, chunkSize: Limit, maxConcurrentBlobChecks: Limit);
		using CancellationTokenSource timeout = new(s_timeout);
		await using (IAsyncEnumerator<ReferenceResolutionItem> iterator = resolver.ResolveReferencesAsync(s_ns, Payload(Enumerable.Range(1, 96).Select(Id).ToArray()), timeout.Token).GetAsyncEnumerator())
		{
			Task<bool> next = iterator.MoveNextAsync().AsTask();
			await saturated.Task.WaitAsync(s_timeout);
			release.TrySetResult();
			Assert.IsTrue(await next);
			Assert.AreEqual(Id(1), iterator.Current.Blob);
		}
		Assert.AreEqual(0, active);
		Assert.IsTrue(calls < 96);
		Assert.IsFalse(timeout.IsCancellationRequested);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task RepeatedContentIdsAndSharedBlobsCoalesceWithinResolutionAsync(bool v2)
	{
		ContentId first = ContentId.FromBlobIdentifier(Id(1)), second = ContentId.FromBlobIdentifier(Id(4));
		BlobId shared = Id(2), chunk = Id(3), other = Id(5);
		TaskCompletionSource contentEntered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource contentRelease = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource blobEntered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource blobRelease = new(TaskCreationOptions.RunContinuationsAsynchronously);
		Mock<IContentIdResolver> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, first, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, ContentId id, bool mustBeContentId, Func<BlobId, CancellationToken, Task<bool>>? blobExists, CancellationToken token) =>
			{
				contentEntered.TrySetResult();
				await contentRelease.Task.WaitAsync(token);
				return new[] { shared, chunk };
			});
		contentIds.Setup(c => c.ResolveAsync(s_ns, second, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>())).ReturnsAsync(new[] { chunk, other });
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, It.IsAny<BlobId>(), null, false, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, BlobId blob, List<string>? layers, bool ignoreRemote, CancellationToken token) =>
			{
				blobEntered.TrySetResult();
				await blobRelease.Task.WaitAsync(token);
				return true;
			});
		ReferenceResolver resolver = Resolver(blobs.Object, contentIds.Object, v2);
		BlobId[] dependencies = Enumerable.Repeat(first.AsBlobIdentifier(), 96).Concat(new[] { second.AsBlobIdentifier(), shared }).ToArray();
		using CancellationTokenSource timeout = new(s_timeout);
		Task<ReferenceResolutionResult> resolution = resolver.ResolveReferencesToListAsync(s_ns, Payload(dependencies), timeout.Token);
		try
		{
			await contentEntered.Task.WaitAsync(s_timeout);
			contentIds.Verify(c => c.ResolveAsync(s_ns, first, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()), Times.Once);
			contentRelease.TrySetResult();
			await blobEntered.Task.WaitAsync(s_timeout);
			blobs.Verify(b => b.ExistsAsync(s_ns, shared, null, false, It.IsAny<CancellationToken>()), Times.Once);
		}
		finally
		{
			contentRelease.TrySetResult();
			blobRelease.TrySetResult();
		}
		ReferenceResolutionResult result = await resolution;
		Assert.IsTrue(result.Summary.IsComplete);
		Assert.AreEqual(195, result.Blobs.Count);
		Assert.AreEqual(97, result.Blobs.Count(blob => blob.Equals(shared)));
		Assert.AreEqual(97, result.Blobs.Count(blob => blob.Equals(chunk)));
		contentIds.Verify(c => c.ResolveAsync(s_ns, first, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()), Times.Once);
		contentIds.Verify(c => c.ResolveAsync(s_ns, second, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()), Times.Once);
		foreach (BlobId blob in new[] { shared, chunk, other })
		{
			blobs.Verify(b => b.ExistsAsync(s_ns, blob, null, false, It.IsAny<CancellationToken>()), Times.Once);
		}
		Assert.IsFalse(timeout.IsCancellationRequested);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CombinedCandidatesShareCacheWithFinalValidationAsync(bool v2)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId mapped = Id(2);
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, mapped, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		Mock<IContentIdStore> scylla = new(), datastore = new();
		foreach (Mock<IContentIdStore> store in new[] { scylla, datastore })
		{
			store.Setup(c => c.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()))
				.Returns(new[] { new ContentIdMapping(1, new[] { mapped }) }.ToAsyncEnumerable());
		}
		IOptionsMonitor<GalileoSettings> settings = Mock.Of<IOptionsMonitor<GalileoSettings>>(s => s.CurrentValue == new GalileoSettings { WriteOnly = false, Repair = false });
		await using GalileoTelemetryCapture telemetry = new();
		GalileoContentIdStore storePair = new(scylla.Object, datastore.Object, settings, NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run);
		ContentIdResolver contentIds = new(storePair, blobs.Object);
		ReferenceResolver resolver = Resolver(blobs.Object, contentIds, v2);
		ReferenceResolutionResult result = await resolver.ResolveReferencesToListAsync(s_ns, Payload(new[] { contentId.AsBlobIdentifier(), contentId.AsBlobIdentifier() }));
		Assert.IsTrue(result.Summary.IsComplete);
		CollectionAssert.AreEqual(new[] { mapped, mapped }, result.Blobs.ToArray());
		scylla.Verify(c => c.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()), Times.Once);
		datastore.Verify(c => c.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()), Times.Once);
		blobs.Verify(b => b.ExistsAsync(s_ns, mapped, null, false, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CacheStateDoesNotEscapeIntoConsumersOrOtherResolutionsAsync(bool v2)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId mapped = Id(2);
		bool present = true;
		Mock<IContentIdResolver> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>())).ReturnsAsync(new[] { mapped });
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, mapped, null, false, It.IsAny<CancellationToken>())).Returns(() => Task.FromResult(present));
		ReferenceResolver resolver = Resolver(blobs.Object, contentIds.Object, v2);
		CbObject payload = Payload(new[] { contentId.AsBlobIdentifier() });
		await using IAsyncEnumerator<ReferenceResolutionItem> iterator = resolver.ResolveReferencesAsync(s_ns, payload).GetAsyncEnumerator();
		Assert.IsTrue(await iterator.MoveNextAsync());
		Assert.AreEqual(mapped, iterator.Current.Blob);
		present = false;
		Assert.IsFalse(await blobs.Object.ExistsAsync(s_ns, mapped));
		ReferenceResolutionSummary second = await resolver.ValidateReferencesAsync(s_ns, payload);
		CollectionAssert.AreEqual(new[] { contentId }, second.MissingContentIds.ToArray());
		Assert.IsFalse(await iterator.MoveNextAsync());
		contentIds.Verify(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()), Times.Exactly(2));
		blobs.Verify(b => b.ExistsAsync(s_ns, mapped, null, false, It.IsAny<CancellationToken>()), Times.Exactly(3));
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task MissingOrInvalidContentIdLookupsAreRetriedAsync(bool v2, bool invalid)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId mapped = Id(2);
		Mock<IContentIdResolver> contentIds = ContentIds();
		if (invalid)
		{
			contentIds.SetupSequence(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()))
				.ThrowsAsync(new InvalidContentIdException(contentId)).ReturnsAsync(new[] { mapped });
		}
		else
		{
			contentIds.SetupSequence(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()))
				.ReturnsAsync((BlobId[]?)null).ReturnsAsync(new[] { mapped });
		}
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, mapped, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		ReferenceResolver resolver = Resolver(blobs.Object, contentIds.Object, v2, chunkSize: 1);
		ReferenceResolutionResult result = await resolver.ResolveReferencesToListAsync(s_ns, Payload(new[] { contentId.AsBlobIdentifier(), contentId.AsBlobIdentifier() }));
		CollectionAssert.AreEqual(new[] { mapped }, result.Blobs.ToArray());
		CollectionAssert.AreEqual(new[] { contentId.AsBlobIdentifier() }, result.Summary.MissingValidationBlobs.ToArray());
		contentIds.Verify(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()), Times.Exactly(2));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MissingBlobChecksAreRetriedWithinResolutionAsync(bool v2)
	{
		BlobId blob = Id(1);
		Mock<IBlobService> blobs = Blobs();
		blobs.SetupSequence(b => b.ExistsAsync(s_ns, blob, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(false).ReturnsAsync(true);
		ReferenceResolver resolver = Resolver(blobs.Object, ContentIds().Object, v2, chunkSize: 1);
		ReferenceResolutionResult result = await resolver.ResolveReferencesToListAsync(s_ns, Payload(new[] { blob, blob }));
		CollectionAssert.AreEqual(new[] { blob }, result.Blobs.ToArray());
		CollectionAssert.AreEqual(new[] { blob }, result.Summary.MissingValidationBlobs.ToArray());
		blobs.Verify(b => b.ExistsAsync(s_ns, blob, null, false, It.IsAny<CancellationToken>()), Times.Exactly(2));
	}

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(false, true)]
	[DataRow(true, false)]
	[DataRow(true, true)]
	public async Task CancellationDrainsSharedLookupsAndNextResolutionCanRetryAsync(bool v2, bool blockContentId)
	{
		TaskCompletionSource entered = new(TaskCreationOptions.RunContinuationsAsynchronously);
		int calls = 0, active = 0;
		bool block = true;
		async Task WaitForLookupAsync(CancellationToken token)
		{
			Interlocked.Increment(ref calls);
			if (block)
			{
				Interlocked.Increment(ref active);
				entered.TrySetResult();
				try
				{
					await Task.Delay(Timeout.InfiniteTimeSpan, token);
				}
				finally
				{
					Interlocked.Decrement(ref active);
				}
			}
		}
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId mapped = Id(2);
		Mock<IContentIdResolver> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, ContentId id, bool mustBeContentId, Func<BlobId, CancellationToken, Task<bool>>? blobExists, CancellationToken token) =>
			{
				if (blockContentId)
				{
					await WaitForLookupAsync(token);
				}
				return new[] { mapped };
			});
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, mapped, null, false, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, BlobId blob, List<string>? layers, bool ignoreRemote, CancellationToken token) =>
			{
				if (!blockContentId)
				{
					await WaitForLookupAsync(token);
				}
				return true;
			});
		ReferenceResolver resolver = Resolver(blobs.Object, contentIds.Object, v2);
		CbObject payload = Payload(Enumerable.Repeat(contentId.AsBlobIdentifier(), 96).ToArray());
		using CancellationTokenSource cancellation = new(s_timeout);
		Task<ReferenceResolutionSummary> resolution = resolver.ValidateReferencesAsync(s_ns, payload, cancellation.Token);
		await entered.Task.WaitAsync(s_timeout);
		Assert.AreEqual(1, calls);
		await cancellation.CancelAsync();
		await Assert.ThrowsAsync<OperationCanceledException>(() => resolution);
		Assert.AreEqual(0, active);
		block = false;
		Assert.IsTrue((await resolver.ValidateReferencesAsync(s_ns, payload)).IsComplete);
		Assert.AreEqual(2, calls);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task MetadataTraversalKeepsItsOwnLookupBehaviorAsync(bool v2)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId mapped = Id(2);
		Mock<IContentIdResolver> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>())).ReturnsAsync(new[] { mapped });
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, mapped, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		ReferenceResolver resolver = Resolver(blobs.Object, contentIds.Object, v2);
		CbObject payload = Payload(new[] { contentId.AsBlobIdentifier(), contentId.AsBlobIdentifier() });
		Assert.IsTrue((await resolver.ValidateReferencesAsync(s_ns, payload)).IsComplete);
		int attachments = 0;
		await foreach (AttachmentResolutionItem item in resolver.GetAttachmentsAsync(s_ns, payload, CancellationToken.None))
		{
			Assert.IsFalse(item.IsMissing);
			attachments++;
		}
		Assert.AreEqual(2, attachments);
		contentIds.Verify(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>()), Times.Exactly(3));
		blobs.Verify(b => b.ExistsAsync(s_ns, mapped, null, false, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CandidateSelectionUsesWeightsAndReusesChunksAcrossAlternativesAsync(bool v2)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId shared = Id(2), missing = Id(3), available = Id(4);
		Mock<IContentIdStore> store = new();
		store.Setup(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>())).Returns(new[]
		{
			new ContentIdMapping(20, new[] { shared, available }),
			new ContentIdMapping(0, Array.Empty<BlobId>()),
			new ContentIdMapping(10, new[] { shared, missing })
		}.ToAsyncEnumerable());
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, shared, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		blobs.Setup(b => b.ExistsAsync(s_ns, available, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		ReferenceResolver resolver = Resolver(blobs.Object, new ContentIdResolver(store.Object, blobs.Object), v2);
		ReferenceResolutionResult result = await resolver.ResolveReferencesToListAsync(s_ns, Payload(new[] { contentId.AsBlobIdentifier(), contentId.AsBlobIdentifier() }));
		Assert.IsTrue(result.Summary.IsComplete);
		CollectionAssert.AreEqual(new[] { shared, available, shared, available }, result.Blobs.ToArray());
		store.Verify(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()), Times.Once);
		foreach (BlobId blob in new[] { shared, missing, available })
		{
			blobs.Verify(b => b.ExistsAsync(s_ns, blob, null, false, It.IsAny<CancellationToken>()), Times.Once);
		}
		blobs.Verify(b => b.ExistsAsync(s_ns, contentId.AsBlobIdentifier(), null, false, It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	public async Task CachedCandidatesAreRevalidatedAndRawFallbackRemainsOptionalAsync()
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId preferred = Id(2), alternate = Id(3);
		bool preferredPresent = false, alternatePresent = true;
		Mock<IContentIdStore> store = new();
		store.Setup(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>())).Returns(new[]
		{
			new ContentIdMapping(1, new[] { preferred }), new ContentIdMapping(2, new[] { alternate })
		}.ToAsyncEnumerable());
		MemoryCachedContentIdStore cached = new(store.Object, Mock.Of<IOptionsMonitor<MemoryCacheContentIdSettings>>(s => s.CurrentValue == new MemoryCacheContentIdSettings()));
		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, preferred, null, false, It.IsAny<CancellationToken>())).Returns(() => Task.FromResult(preferredPresent));
		blobs.Setup(b => b.ExistsAsync(s_ns, alternate, null, false, It.IsAny<CancellationToken>())).Returns(() => Task.FromResult(alternatePresent));
		blobs.Setup(b => b.ExistsAsync(s_ns, contentId.AsBlobIdentifier(), null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		ContentIdResolver resolver = new(cached, blobs.Object);
		CollectionAssert.AreEqual(new[] { alternate }, await resolver.ResolveAsync(s_ns, contentId, mustBeContentId: true));
		preferredPresent = true;
		CollectionAssert.AreEqual(new[] { preferred }, await resolver.ResolveAsync(s_ns, contentId, mustBeContentId: true));
		preferredPresent = false;
		alternatePresent = false;
		CollectionAssert.AreEqual(new[] { contentId.AsBlobIdentifier() }, await resolver.ResolveAsync(s_ns, contentId));
		Assert.IsNull(await resolver.ResolveAsync(s_ns, contentId, mustBeContentId: true));
		store.Verify(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task CandidateCacheIsolatesMutableMetadataAsync(bool mutateUnderlyingStore)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		int selected = 0;
		ContentIdMapping[] source =
		[
			new ContentIdMapping(1, [Id(2), Id(3)]) { OnResolved = () => selected++ },
			new ContentIdMapping(2, [Id(4)])
		];
		Mock<IContentIdStore> store = new();
		store.Setup(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>())).Returns(source.ToAsyncEnumerable());
		MemoryCachedContentIdStore cached = new(store.Object, Mock.Of<IOptionsMonitor<MemoryCacheContentIdSettings>>(s => s.CurrentValue == new MemoryCacheContentIdSettings()));
		ContentIdMapping[] first = await cached.GetContentIdMappingsAsync(s_ns, contentId, CancellationToken.None).ToArrayAsync();

		Mutate(mutateUnderlyingStore ? source : first);
		AssertMappings(mutateUnderlyingStore ? first : source);
		ContentIdMapping[] hit = await cached.GetContentIdMappingsAsync(s_ns, contentId, CancellationToken.None).ToArrayAsync();
		AssertMappings(hit);
		Mutate(hit);
		AssertMappings(await cached.GetContentIdMappingsAsync(s_ns, contentId, CancellationToken.None).ToArrayAsync());
		Assert.AreEqual(0, selected, "Copying and enumerating candidates must not invoke selection callbacks.");

		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, It.IsAny<BlobId>(), null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		ContentIdResolver resolver = new(cached, blobs.Object);
		CollectionAssert.AreEqual(new[] { Id(2), Id(3) }, await resolver.ResolveAsync(s_ns, contentId, mustBeContentId: true));
		Assert.AreEqual(1, selected);
		store.Verify(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()), Times.Once);

		static void Mutate(ContentIdMapping[] mappings)
		{
			mappings[0].Weight = 99;
			mappings[0].ReferencedBlobs[0] = Id(7);
			mappings[0].ReferencedBlobs[1].HashData[0] = 8;
			mappings[1].ReferencedBlobs = [Id(9)];
		}

		static void AssertMappings(ContentIdMapping[] mappings)
		{
			CollectionAssert.AreEqual(new[] { 1, 2 }, mappings.Select(mapping => mapping.Weight).ToArray());
			CollectionAssert.AreEqual(new[] { Id(2), Id(3) }, mappings[0].ReferencedBlobs);
			CollectionAssert.AreEqual(new[] { Id(4) }, mappings[1].ReferencedBlobs);
		}
	}

	[TestMethod]
	public async Task CandidateCacheInvalidatesOnlyAfterSuccessfulWritesAsync()
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		BlobId first = Id(2), second = Id(3);
		MemoryContentIdStore memory = new();
		await memory.PutAsync(s_ns, contentId, new[] { first }, 20, 100, CancellationToken.None);
		Mock<IContentIdStore> store = new();
		store.Setup(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, CancellationToken token) => memory.GetContentIdMappingsAsync(ns, id, token));
		store.SetupSequence(s => s.PutAsync(s_ns, contentId, new[] { second }, 10, 100, It.IsAny<CancellationToken>()))
			.ThrowsAsync(new InvalidOperationException("write failed")).Returns(Task.CompletedTask);
		MemoryCachedContentIdStore cached = new(store.Object, Mock.Of<IOptionsMonitor<MemoryCacheContentIdSettings>>(s => s.CurrentValue == new MemoryCacheContentIdSettings()));
		Assert.AreEqual(1, (await cached.GetContentIdMappingsAsync(s_ns, contentId, CancellationToken.None).ToArrayAsync()).Length);
		await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => cached.PutAsync(s_ns, contentId, new[] { second }, 10, 100, CancellationToken.None));
		Assert.AreEqual(1, (await cached.GetContentIdMappingsAsync(s_ns, contentId, CancellationToken.None).ToArrayAsync()).Length);
		store.Verify(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()), Times.Once);
		await memory.PutAsync(s_ns, contentId, new[] { second }, 10, 100, CancellationToken.None);
		await cached.PutAsync(s_ns, contentId, new[] { second }, 10, 100, CancellationToken.None);
		Assert.AreEqual(2, (await cached.GetContentIdMappingsAsync(s_ns, contentId, CancellationToken.None).ToArrayAsync()).Length);
		store.Verify(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()), Times.Exactly(2));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task GalileoDrainsCandidateReadWhenPrimaryFailsAsync(bool v2)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		TaskCompletionSource canceled = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		bool disposed = false;
		Mock<IContentIdStore> primary = new(), secondary = new();
		InvalidOperationException failure = new("primary failed");
		primary.Setup(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>())).Throws(failure);
		secondary.Setup(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, CancellationToken token) => ReadSecondaryAsync(token));
		Mock<IBlobService> blobs = Blobs();
		IOptionsMonitor<GalileoSettings> settings = Mock.Of<IOptionsMonitor<GalileoSettings>>(s => s.CurrentValue == new GalileoSettings { WriteOnly = false, Repair = false });
		await using GalileoTelemetryCapture telemetry = new();
		GalileoContentIdStore stores = new(primary.Object, secondary.Object, settings, NullLogger<GalileoContentIdStore>.Instance, telemetry.Telemetry, telemetry.Run);
		ReferenceResolver resolver = Resolver(blobs.Object, new ContentIdResolver(stores, blobs.Object), v2);
		using CancellationTokenSource timeout = new(s_timeout);
		Task<ReferenceResolutionSummary> resolution = resolver.ValidateReferencesAsync(s_ns, Payload(new[] { contentId.AsBlobIdentifier() }), timeout.Token);
		try
		{
			await canceled.Task.WaitAsync(s_timeout);
			Assert.IsFalse(resolution.IsCompleted, "The canceled secondary enumerator must finish before the failure escapes.");
		}
		finally
		{
			release.TrySetResult();
		}
		Assert.AreSame(failure, await Assert.ThrowsExactlyAsync<InvalidOperationException>(() => resolution));
		Assert.IsTrue(disposed);
		Assert.IsFalse(timeout.IsCancellationRequested);
		blobs.VerifyNoOtherCalls();

		async IAsyncEnumerable<ContentIdMapping> ReadSecondaryAsync([EnumeratorCancellation] CancellationToken cancellationToken)
		{
			try
			{
				await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				yield break;
			}
			finally
			{
				canceled.TrySetResult();
				await release.Task.WaitAsync(s_timeout, CancellationToken.None);
				disposed = true;
			}
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ScyllaMappingsRetryAfterLaterPageFailureAsync(bool scylla)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		Mock<IMapper> mapper = new(MockBehavior.Strict);
		List<string> profiles = new();
		if (scylla)
		{
			SetupPages(new ScyllaContentId(contentId.AsBlobIdentifier(), [Id(2)], 1), new ScyllaContentId(contentId.AsBlobIdentifier(), [Id(3)], 2));
		}
		else
		{
			SetupPages(new CassandraContentId(contentId.AsBlobIdentifier(), [Id(2)], 1), new CassandraContentId(contentId.AsBlobIdentifier(), [Id(3)], 2));
		}
		Mock<IScyllaSessionManager> manager = new();
		manager.SetupGet(session => session.IsScylla).Returns(scylla);
		manager.Setup(session => session.GetSessionForReplicatedKeyspace()).Returns(Mock.Of<ISession>());
		ScyllaContentIdStore store = new(manager.Object, s_tracer,
			Mock.Of<IOptionsMonitor<ScyllaSettings>>(settings => settings.CurrentValue == new ScyllaSettings { AvoidSchemaChanges = true, UseConsistentContentIdResolve = true }), mapper.Object);

		ContentIdMapping[] result = await store.GetContentIdMappingsAsync(s_ns, contentId, CancellationToken.None).ToArrayAsync();

		Assert.AreEqual(2, result.Length, "The failed attempt's partial rows must be discarded.");
		CollectionAssert.AreEqual(new[] { Id(2), Id(3) }, result.SelectMany(mapping => mapping.ReferencedBlobs).ToArray());
		CollectionAssert.AreEqual(new[] { "local_consistent", "local_consistent", "default", "default" }, profiles);

		void SetupPages<T>(T first, T second)
		{
			mapper.Setup(m => m.FetchPageAsync<T>(It.IsAny<Cql>())).Returns((Cql query) =>
			{
				profiles.Add(query.ExecutionProfile);
				int call = profiles.Count;
				if (call == 2)
				{
					return Task.FromException<IPage<T>>(new UnavailableException(ConsistencyLevel.LocalQuorum, 2, 1));
				}
				Mock<IPage<T>> page = new();
				page.SetupGet(p => p.PagingState).Returns(call == 4 ? null! : [1]);
				page.Setup(p => p.GetEnumerator()).Returns(() => ((IEnumerable<T>)new[] { call == 4 ? second : first }).GetEnumerator());
				return Task.FromResult(page.Object);
			});
		}
	}

	[TestMethod]
	[DataRow(false, false, false)]
	[DataRow(false, false, true)]
	[DataRow(false, true, false)]
	[DataRow(false, true, true)]
	[DataRow(true, false, false)]
	[DataRow(true, false, true)]
	[DataRow(true, true, false)]
	[DataRow(true, true, true)]
	public async Task ScyllaRetryExhaustionPreservesOptionalRawFallbackAsync(bool scylla, bool laterPage, bool rawPresent)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		Mock<IMapper> mapper = new(MockBehavior.Strict);
		List<string> profiles = new();
		List<UnavailableException> failures = new();
		if (scylla)
		{
			SetupPages(new ScyllaContentId(contentId.AsBlobIdentifier(), [Id(2)], 1));
		}
		else
		{
			SetupPages(new CassandraContentId(contentId.AsBlobIdentifier(), [Id(2)], 1));
		}
		Mock<IScyllaSessionManager> manager = new();
		manager.SetupGet(session => session.IsScylla).Returns(scylla);
		manager.Setup(session => session.GetSessionForReplicatedKeyspace()).Returns(Mock.Of<ISession>());
		ScyllaContentIdStore store = new(manager.Object, s_tracer,
			Mock.Of<IOptionsMonitor<ScyllaSettings>>(settings => settings.CurrentValue == new ScyllaSettings { AvoidSchemaChanges = true, UseConsistentContentIdResolve = true }), mapper.Object);
		await using (IAsyncEnumerator<ContentIdMapping> enumerator = store.GetContentIdMappingsAsync(s_ns, contentId, CancellationToken.None).GetAsyncEnumerator())
		{
			ContentIdStoreUnavailableException failure = await Assert.ThrowsExactlyAsync<ContentIdStoreUnavailableException>(() => enumerator.MoveNextAsync().AsTask());
			Assert.AreSame(failures[^1], failure.InnerException, "Even a later-page outage must fail before yielding any candidates.");
			AssertRetries();
		}

		Mock<IBlobService> blobs = Blobs();
		blobs.Setup(b => b.ExistsAsync(s_ns, contentId.AsBlobIdentifier(), null, false, It.IsAny<CancellationToken>())).ReturnsAsync(rawPresent);
		ContentIdResolver resolver = new(store, blobs.Object);
		foreach (bool mustBeContentId in new[] { false, true })
		{
			profiles.Clear();
			failures.Clear();
			if (!mustBeContentId && rawPresent)
			{
				CollectionAssert.AreEqual(new[] { contentId.AsBlobIdentifier() }, await resolver.ResolveAsync(s_ns, contentId, mustBeContentId));
			}
			else
			{
				ContentIdStoreUnavailableException failure = await Assert.ThrowsExactlyAsync<ContentIdStoreUnavailableException>(() => resolver.ResolveAsync(s_ns, contentId, mustBeContentId));
				Assert.AreSame(failures[^1], failure.InnerException);
			}
			AssertRetries();
		}
		blobs.Verify(b => b.ExistsAsync(s_ns, contentId.AsBlobIdentifier(), null, false, It.IsAny<CancellationToken>()), Times.Once);
		blobs.VerifyNoOtherCalls();

		void AssertRetries()
		{
			Assert.AreEqual(3, failures.Count);
			string[] expected = laterPage
				? ["local_consistent", "local_consistent", "default", "default", "default", "default"]
				: ["local_consistent", "default", "default"];
			CollectionAssert.AreEqual(expected, profiles);
		}

		void SetupPages<T>(T first)
		{
			mapper.Setup(m => m.FetchPageAsync<T>(It.IsAny<Cql>())).Returns((Cql query) =>
			{
				profiles.Add(query.ExecutionProfile);
				if (!laterPage || profiles.Count % 2 == 0)
				{
					UnavailableException failure = new(ConsistencyLevel.LocalQuorum, 2, 1);
					failures.Add(failure);
					return Task.FromException<IPage<T>>(failure);
				}
				Mock<IPage<T>> page = new();
				page.SetupGet(p => p.PagingState).Returns([1]);
				page.Setup(p => p.GetEnumerator()).Returns(() => ((IEnumerable<T>)new[] { first }).GetEnumerator());
				return Task.FromResult(page.Object);
			});
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task OtherCandidateFailuresDoNotUseRawFallbackAsync(bool mustBeContentId)
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		Exception[] failures = [new RemoteServiceException("query failed"), new InvalidContentIdException(contentId), new OperationCanceledException()];
		foreach (Exception failure in failures)
		{
			Mock<IContentIdStore> store = new();
			store.Setup(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>())).Throws(failure);
			Mock<IBlobService> blobs = Blobs();
			ContentIdResolver resolver = new(store.Object, blobs.Object);
			Assert.AreSame(failure, await Assert.ThrowsAsync<Exception>(() => resolver.ResolveAsync(s_ns, contentId, mustBeContentId)));
			blobs.VerifyNoOtherCalls();
		}
	}

	[TestMethod]
	public async Task UnavailableCandidateFallbackUsesSuppliedAvailabilityCallbackAsync()
	{
		ContentId contentId = ContentId.FromBlobIdentifier(Id(1));
		ContentIdStoreUnavailableException failure = new("replicas unavailable", new UnavailableException(ConsistencyLevel.LocalQuorum, 2, 1));
		Mock<IContentIdStore> store = new();
		store.Setup(s => s.GetContentIdMappingsAsync(s_ns, contentId, It.IsAny<CancellationToken>())).Throws(failure);
		Mock<IBlobService> blobs = Blobs();
		ContentIdResolver resolver = new(store.Object, blobs.Object);
		using CancellationTokenSource cancellation = new();
		int checks = 0;
		CollectionAssert.AreEqual(new[] { contentId.AsBlobIdentifier() }, await resolver.ResolveAsync(s_ns, contentId, blobExists: AvailableAsync, cancellationToken: cancellation.Token));
		Assert.AreEqual(1, checks);
		await Assert.ThrowsExactlyAsync<OperationCanceledException>(() => resolver.ResolveAsync(s_ns, contentId, blobExists: CanceledAsync, cancellationToken: cancellation.Token));
		blobs.VerifyNoOtherCalls();

		Task<bool> AvailableAsync(BlobId blob, CancellationToken token)
		{
			Assert.AreEqual(contentId.AsBlobIdentifier(), blob);
			Assert.AreEqual(cancellation.Token, token);
			checks++;
			return Task.FromResult(true);
		}

		async Task<bool> CanceledAsync(BlobId blob, CancellationToken token)
		{
			await cancellation.CancelAsync();
			token.ThrowIfCancellationRequested();
			return true;
		}
	}

	private sealed class ControlledReadStream : Stream
	{
		public TaskCompletionSource Entered { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		public TaskCompletionSource Release { get; } = new(TaskCreationOptions.RunContinuationsAsynchronously);
		public bool IsDisposed { get; private set; }
		public override bool CanRead => true;
		public override bool CanSeek => false;
		public override bool CanWrite => false;
		public override long Length => 1;
		public override long Position { get => 0; set => throw new NotSupportedException(); }
		public override void Flush() => throw new NotSupportedException();
		public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();
		public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
		public override void SetLength(long value) => throw new NotSupportedException();
		public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			Entered.TrySetResult();
			await Release.Task.WaitAsync(cancellationToken);
			throw new InvalidOperationException("child read failed");
		}
		public override async ValueTask DisposeAsync()
		{
			IsDisposed = true;
			await base.DisposeAsync();
		}
	}

	private static BlobId Id(int value)
	{
		byte[] bytes = new byte[20];
		bytes[0] = (byte)value;
		return new BlobId(bytes);
	}

	private static CbObject Payload(BlobId[] binary, BlobId[]? children = null)
	{
		CbWriter writer = new();
		writer.BeginObject();
		for (int index = 0; index < binary.Length; index++)
		{
			writer.WriteBinaryAttachment($"binary{index}", binary[index].AsIoHash());
		}
		if (children != null)
		{
			for (int index = 0; index < children.Length; index++)
			{
				writer.WriteObjectAttachment($"child{index}", children[index].AsIoHash());
			}
		}
		writer.EndObject();
		return writer.ToObject();
	}

	private static Mock<IContentIdResolver> ContentIds()
	{
		Mock<IContentIdResolver> contentIds = new();
		contentIds.Setup(c => c.ResolveAsync(s_ns, It.IsAny<ContentId>(), false, It.IsAny<Func<BlobId, CancellationToken, Task<bool>>?>(), It.IsAny<CancellationToken>())).ReturnsAsync((BlobId[]?)null);
		return contentIds;
	}

	private static Mock<IBlobService> Blobs() => new();

	private static ReferenceResolver Resolver(IBlobService blobs, IContentIdResolver contentIds, bool v2, int chunkSize = 64, int maxConcurrentBlobChecks = 8) => new(blobs, contentIds,
		Mock.Of<IOptionsMonitor<ReferenceResolverSettings>>(s => s.CurrentValue == new ReferenceResolverSettings { UseV2ReferenceResolving = v2, ChunkSize = chunkSize, MaxConcurrentBlobChecks = maxConcurrentBlobChecks }), s_tracer);
}

internal sealed class ResolutionExceptionCounter : IDisposable
{
	private readonly BlobId? _allowedMissingBlob;
	private int _count;
	public int Count => Volatile.Read(ref _count);
	public ResolutionExceptionCounter(BlobId? allowedMissingBlob = null)
	{
		_allowedMissingBlob = allowedMissingBlob;
		AppDomain.CurrentDomain.FirstChanceException += OnException;
	}
	private void OnException(object? sender, FirstChanceExceptionEventArgs args)
	{
		// Reading the intentionally missing child still uses the lower-level throwing blob API.
		if (args.Exception.GetType() == typeof(BlobNotFoundException) && ((BlobNotFoundException)args.Exception).Blob.Equals(_allowedMissingBlob))
		{
			return;
		}
		if (args.Exception.GetType().Assembly == typeof(ReferenceResolver).Assembly)
		{
			Interlocked.Increment(ref _count);
		}
	}
	public void Dispose() => AppDomain.CurrentDomain.FirstChanceException -= OnException;
}
