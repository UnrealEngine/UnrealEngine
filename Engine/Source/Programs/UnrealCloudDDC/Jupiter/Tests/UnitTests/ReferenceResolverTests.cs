// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.ExceptionServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.Implementation;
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
		Mock<IContentIdStore> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<CancellationToken>())).ReturnsAsync(new[] { mappedMissing });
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
		Mock<IContentIdStore> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, contentId, false, It.IsAny<CancellationToken>())).ReturnsAsync(new[] { mapped });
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
		Mock<IContentIdStore> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, It.IsAny<ContentId>(), false, It.IsAny<CancellationToken>()))
			.Returns(async (NamespaceId ns, ContentId id, bool mustBeContentId, CancellationToken token) =>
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
		Mock<IContentIdStore> contentIds = ContentIds();
		contentIds.Setup(c => c.ResolveAsync(s_ns, It.IsAny<ContentId>(), false, It.IsAny<CancellationToken>())).ThrowsAsync(new InvalidContentIdException(ContentId.FromBlobIdentifier(binary)));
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

	private static Mock<IContentIdStore> ContentIds()
	{
		Mock<IContentIdStore> contentIds = new();
		contentIds.Setup(c => c.ResolveAsync(s_ns, It.IsAny<ContentId>(), false, It.IsAny<CancellationToken>())).ReturnsAsync((BlobId[]?)null);
		return contentIds;
	}

	private static Mock<IBlobService> Blobs() => new();

	private static ReferenceResolver Resolver(IBlobService blobs, IContentIdStore contentIds, bool v2, int chunkSize = 64) => new(blobs, contentIds,
		Mock.Of<IOptionsMonitor<ReferenceResolverSettings>>(s => s.CurrentValue == new ReferenceResolverSettings { UseV2ReferenceResolving = v2, ChunkSize = chunkSize }), s_tracer);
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
