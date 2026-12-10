// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.AspNetCore.Http;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;

namespace Jupiter.Tests.Unit;

[TestClass]
public class GalileoMigrationTests
{
	private static readonly NamespaceId s_namespace = new NamespaceId("galileo-migration");
	private static readonly BucketId s_bucket = new BucketId("bucket");
	private static readonly RefId s_ref = new RefId(new string('1', 40));
	private static readonly BlobId s_blob = new BlobId(new byte[20]);
	private static readonly TimeSpan s_timeout = TimeSpan.FromSeconds(10);

	[TestMethod]
	[DataRow(false, false)]
	[DataRow(true, false)]
	[DataRow(false, true)]
	[DataRow(true, true)]
	public async Task ReferenceRepairDoesNotDelayResponseAsync(bool mismatch, bool failRepair)
	{
		await using GalileoTelemetryCapture telemetry = new();
		using AmbientRequest requestContext = new();
		using BlockingRepair repair = new BlockingRepair(failRepair);
		RepairLogger<GalileoReferencesStore> logger = new RepairLogger<GalileoReferencesStore>();
		Mock<IReferencesStore> scylla = new Mock<IReferencesStore>();
		Mock<IReferencesStore> datastore = new Mock<IReferencesStore>();
		byte[] payload = [1, 2, 3];
		byte[]? repairPayload = null;
		RefRecord record = new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, payload, s_blob, true);
		TaskCompletionSource<RefRecord?> comparison = new TaskCompletionSource<RefRecord?>(TaskCreationOptions.RunContinuationsAsynchronously);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(record);
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).Returns(comparison.Task);
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_blob, It.IsAny<byte[]>(), true, true, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, BucketId bucket, RefId key, BlobId blob, byte[] bytes, bool finalized, bool overwrite, CancellationToken token) =>
			{
				repairPayload = bytes;
				return repair.Run(token);
			});
		GalileoReferencesStore store = new GalileoReferencesStore(scylla.Object, datastore.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);
		using CancellationTokenSource request = new CancellationTokenSource();

		Task<RefRecord?> read = store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, request.Token);
		Assert.IsFalse(read.IsCompleted, "The comparison read must still be awaited.");
		if (mismatch)
		{
			comparison.SetResult(new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, null, new BlobId(new string('2', 40)), false));
		}
		else
		{
			comparison.SetResult(null);
		}

		try
		{
			Assert.AreSame(record, await read.WaitAsync(s_timeout));
			await request.CancelAsync();
			await repair.Started.Task.WaitAsync(s_timeout);
			telemetry.AssertCounts("ref", s_namespace.ToString(), 1, 1, 0, 0);
			Assert.IsNull(repair.HttpContext, "Repair must not inherit request context.");
			Assert.AreSame(requestContext.Context, requestContext.Accessor.HttpContext, "Scheduling a repair must preserve the live request.");
			Assert.IsFalse(repair.Token.CanBeCanceled, "Repair must be independent of request cancellation.");
			Assert.IsNotNull(repairPayload);
			Assert.AreNotSame(payload, repairPayload);
			payload[0] = 9;
			CollectionAssert.AreEqual(new byte[] { 1, 2, 3 }, repairPayload);
			Assert.IsFalse(telemetry.IsCompleted, "The response must precede repair completion.");
		}
		finally
		{
			repair.Release();
			await telemetry.DrainAsync();
		}

		Assert.AreEqual(failRepair ? 1 : 0, logger.Errors);
		Assert.AreEqual(0, logger.NonErrors);
		telemetry.AssertCounts("ref", s_namespace.ToString(), 1, 1, failRepair ? 0 : 1, failRepair ? 1 : 0);
		datastore.Verify(s => s.PutAsync(s_namespace, s_bucket, s_ref, s_blob, It.IsAny<byte[]>(), true, true, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false, false, true)]
	[DataRow(false, true, true)]
	[DataRow(true, true, true)]
	[DataRow(true, false, false)]
	[DataRow(true, false, true)]
	public async Task MatchingPayloadRepairOnlyAdvancesFinalizationAsync(bool primaryFinalized, bool secondaryFinalized, bool repairEnabled)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new();
		Mock<IReferencesStore> datastore = new();
		RefRecord primary = new(s_namespace, s_bucket, s_ref, DateTime.UtcNow, null, s_blob, primaryFinalized);
		RefRecord secondary = new(s_namespace, s_bucket, s_ref, DateTime.UtcNow, null, s_blob, secondaryFinalized);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(primary);
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(secondary);
		datastore.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, CancellationToken.None)).ReturnsAsync(RefWriteResult.Complete);
		Func<Task>? pending = null;
		IOptionsMonitor<GalileoSettings> settings = Mock.Of<IOptionsMonitor<GalileoSettings>>(s => s.CurrentValue == new GalileoSettings { Repair = repairEnabled });
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, settings, new RepairLogger<GalileoReferencesStore>(), telemetry.Telemetry, (_, callback) =>
		{
			pending = callback;
			return Task.CompletedTask;
		});
		using CancellationTokenSource request = new();
		Assert.AreSame(primary, await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.None, IReferencesStore.OperationFlags.None, request.Token));
		await request.CancelAsync();
		bool shouldRepair = primaryFinalized && !secondaryFinalized && repairEnabled;
		Assert.AreEqual(shouldRepair, pending != null);
		if (pending != null)
		{
			await pending();
		}
		datastore.Verify(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, CancellationToken.None), shouldRepair ? Times.Once() : Times.Never());
		datastore.Verify(s => s.PutAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<BlobId>(), It.IsAny<byte[]>(), It.IsAny<bool>(), It.IsAny<bool>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task FinalizationRepairFailureDoesNotReplaceOrRecreateTheRefAsync(bool deleted)
	{
		await using GalileoTelemetryCapture telemetry = new();
		using AmbientRequest requestContext = new();
		using BlockingRepair repair = new(false);
		RepairLogger<GalileoReferencesStore> logger = new();
		Mock<IReferencesStore> scylla = new();
		Mock<IReferencesStore> datastore = new();
		RefRecord primary = new(s_namespace, s_bucket, s_ref, DateTime.UtcNow, null, s_blob, true);
		RefRecord secondary = new(s_namespace, s_bucket, s_ref, DateTime.UtcNow, null, s_blob, false);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(primary);
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(secondary);
		datastore.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, It.IsAny<CancellationToken>())).Returns(async (NamespaceId ns, BucketId bucket, RefId key, BlobId hash, CancellationToken token) =>
		{
			await repair.Run(token);
			if (deleted)
			{
				throw new Exception("value not available when finalizing");
			}
			throw new ObjectHashMismatchException(ns, bucket, key, hash, new BlobId(new string('2', 40)));
		});
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);
		using CancellationTokenSource request = new();
		try
		{
			Assert.AreSame(primary, await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, request.Token).WaitAsync(s_timeout));
			await request.CancelAsync();
			await repair.Started.Task.WaitAsync(s_timeout);
			Assert.IsFalse(repair.Token.CanBeCanceled);
			Assert.IsNull(repair.HttpContext);
			Assert.IsFalse(telemetry.IsCompleted);
		}
		finally
		{
			repair.Release();
			await telemetry.DrainAsync();
		}
		Assert.AreEqual(1, logger.Errors);
		Assert.AreEqual(0, logger.NonErrors);
		telemetry.AssertCounts("ref", s_namespace.ToString(), 0, 1, 0, 1);
		datastore.Verify(s => s.PutAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<BlobId>(), It.IsAny<byte[]>(), It.IsAny<bool>(), It.IsAny<bool>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task BlobRepairDoesNotDelayResponseAsync(bool failRepair)
	{
		await using GalileoTelemetryCapture telemetry = new();
		using AmbientRequest requestContext = new();
		using BlockingRepair repair = new BlockingRepair(failRepair);
		RepairLogger<GalileoBlobIndex> logger = new RepairLogger<GalileoBlobIndex>();
		Mock<IBlobIndex> scylla = new Mock<IBlobIndex>();
		Mock<IBlobIndex> datastore = new Mock<IBlobIndex>();
		const string region = "other-region";
		scylla.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_blob, region, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		datastore.Setup(s => s.BlobExistsInRegionAsync(s_namespace, s_blob, region, It.IsAny<CancellationToken>())).ReturnsAsync(false);
		datastore.Setup(s => s.AddBlobToIndexAsync(s_namespace, s_blob, 0, region, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, BlobId blob, ulong rawSize, string? requestedRegion, CancellationToken token) => repair.Run(token));
		GalileoBlobIndex store = new GalileoBlobIndex(scylla.Object, datastore.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);
		using CancellationTokenSource request = new CancellationTokenSource();

		try
		{
			Assert.IsTrue(await store.BlobExistsInRegionAsync(s_namespace, s_blob, region, request.Token).WaitAsync(s_timeout));
			await request.CancelAsync();
			await repair.Started.Task.WaitAsync(s_timeout);
			telemetry.AssertCounts("blob", s_namespace.ToString(), 1, 1, 0, 0);
			Assert.IsNull(repair.HttpContext, "Repair must not inherit request context.");
			Assert.AreSame(requestContext.Context, requestContext.Accessor.HttpContext, "Scheduling a repair must preserve the live request.");
			Assert.IsFalse(repair.Token.CanBeCanceled);
			Assert.IsFalse(telemetry.IsCompleted);
		}
		finally
		{
			repair.Release();
			await telemetry.DrainAsync();
		}

		Assert.AreEqual(failRepair ? 1 : 0, logger.Errors);
		Assert.AreEqual(0, logger.NonErrors);
		telemetry.AssertCounts("blob", s_namespace.ToString(), 1, 1, failRepair ? 0 : 1, failRepair ? 1 : 0);
		datastore.Verify(s => s.AddBlobToIndexAsync(s_namespace, s_blob, 0, region, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ContentIdRepairDoesNotDelayResponseAsync(bool failRepair)
	{
		await using GalileoTelemetryCapture telemetry = new();
		using AmbientRequest requestContext = new();
		using BlockingRepair repair = new BlockingRepair(failRepair);
		RepairLogger<GalileoContentIdStore> logger = new RepairLogger<GalileoContentIdStore>();
		Mock<IContentIdStore> scylla = new Mock<IContentIdStore>();
		Mock<IContentIdStore> datastore = new Mock<IContentIdStore>();
		ContentId contentId = new ContentId(new byte[20]);
		BlobId[] blobs = [s_blob];
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>())).Returns(Array.Empty<ContentIdMapping>().ToAsyncEnumerable());
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, CancellationToken token) => GetMappingsAsync(Task.CompletedTask, blobs, token));
		datastore.Setup(s => s.PutAsync(s_namespace, contentId, blobs, 123, 0, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, BlobId[] referencedBlobs, ulong compressedSize, ulong rawSize, CancellationToken token) => repair.Run(token));
		datastore.Setup(s => s.PutAsync(s_namespace, contentId, blobs, 456, 0, It.IsAny<CancellationToken>())).Returns(Task.CompletedTask);
		Mock<IBlobService> blobService = new();
		blobService.Setup(b => b.ExistsAsync(s_namespace, s_blob, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		GalileoContentIdStore stores = new(scylla.Object, datastore.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);
		ContentIdResolver store = new(stores, blobService.Object);
		using CancellationTokenSource request = new CancellationTokenSource();

		try
		{
			Assert.AreSame(blobs, await store.ResolveAsync(s_namespace, contentId, true, cancellationToken: request.Token).WaitAsync(s_timeout));
			await request.CancelAsync();
			await repair.Started.Task.WaitAsync(s_timeout);
			telemetry.AssertCounts("cid", s_namespace.ToString(), 1, 1, 0, 0);
			Assert.IsNull(repair.HttpContext, "Repair must not inherit request context.");
			Assert.AreSame(requestContext.Context, requestContext.Accessor.HttpContext, "Scheduling a repair must preserve the live request.");
			Assert.IsFalse(repair.Token.CanBeCanceled);
			Assert.IsFalse(telemetry.IsCompleted);
		}
		finally
		{
			repair.Release();
			await telemetry.DrainAsync();
		}

		Assert.AreEqual(failRepair ? 1 : 0, logger.Errors);
		Assert.AreEqual(0, logger.NonErrors);
		telemetry.AssertCounts("cid", s_namespace.ToString(), 1, 1, failRepair ? 0 : 1, failRepair ? 1 : 0);
		scylla.Verify(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()), Times.Once);
		datastore.Verify(s => s.PutAsync(s_namespace, contentId, blobs, 123, 0, It.IsAny<CancellationToken>()), Times.Once);
		datastore.Verify(s => s.PutAsync(s_namespace, contentId, blobs, 456, 0, CancellationToken.None), Times.Never());
	}

	[TestMethod]
	public async Task ContentIdRepairOwnsSelectedMappingSnapshotAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		ContentId contentId = new(new string('3', 40));
		ContentId expectedContentId = new(new string('3', 40));
		BlobId[] expectedBlobs = [new(new string('1', 40)), new(new string('2', 40))];
		ContentIdMapping mapping = new(123, [new(new string('1', 40)), new(new string('2', 40))]);
		Mock<IContentIdStore> scylla = new(), datastore = new();
		scylla.Setup(store => store.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>())).Returns(new[] { mapping }.ToAsyncEnumerable());
		datastore.Setup(store => store.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>())).Returns(Array.Empty<ContentIdMapping>().ToAsyncEnumerable());
		TaskCompletionSource started = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource release = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource<(ContentId Identifier, ContentIdMapping Mapping)> written = new(TaskCreationOptions.RunContinuationsAsynchronously);
		datastore.Setup(store => store.PutAsync(s_namespace, It.IsAny<ContentId>(), It.IsAny<BlobId[]>(), It.IsAny<ulong>(), 0, CancellationToken.None))
			.Returns(async (NamespaceId ns, ContentId id, BlobId[] blobs, ulong compressedSize, ulong rawSize, CancellationToken token) =>
			{
				started.TrySetResult();
				await release.Task.WaitAsync(s_timeout, token);
				written.TrySetResult((id, new ContentIdMapping((int)compressedSize, blobs)));
			});
		Mock<IBlobService> blobService = new();
		blobService.Setup(store => store.ExistsAsync(s_namespace, It.IsAny<BlobId>(), null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		RepairLogger<GalileoContentIdStore> logger = new();
		GalileoContentIdStore combined = new(scylla.Object, datastore.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);
		ContentIdResolver resolver = new(combined, blobService.Object);

		try
		{
			BlobId[]? resolved = await resolver.ResolveAsync(s_namespace, contentId, mustBeContentId: true).WaitAsync(s_timeout);
			Assert.IsNotNull(resolved);
			await started.Task.WaitAsync(s_timeout);
			resolved[0] = new BlobId(new string('9', 40));
			resolved[1].HashData[0] = 0;
			mapping.Weight = 999;
			mapping.ReferencedBlobs = [];
			contentId.HashData[0] = 0;
		}
		finally
		{
			release.TrySetResult();
			await telemetry.DrainAsync();
		}

		(ContentId repairIdentifier, ContentIdMapping repairMapping) = await written.Task.WaitAsync(s_timeout);
		Assert.AreEqual(expectedContentId, repairIdentifier);
		Assert.AreEqual(123, repairMapping.Weight);
		CollectionAssert.AreEqual(expectedBlobs, repairMapping.ReferencedBlobs);
		await telemetry.DrainAsync();
		Assert.AreEqual(0, logger.NonErrors);
		Assert.AreEqual(0, logger.Errors);
		telemetry.AssertCounts("cid", s_namespace.ToString(), 1, 1, 1, 0);
	}

	[TestMethod]
	public async Task ContentIdUnavailablePrimaryDoesNotOverwriteAvailableSecondaryAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		ContentId contentId = new(new string('3', 40));
		BlobId secondaryBlob = new(new string('2', 40));
		MemoryContentIdStore scylla = new(), datastore = new();
		await scylla.PutAsync(s_namespace, contentId, [s_blob], 1, 10, CancellationToken.None);
		await datastore.PutAsync(s_namespace, contentId, [secondaryBlob], 2, 10, CancellationToken.None);
		Mock<IBlobService> blobs = new();
		blobs.Setup(store => store.ExistsAsync(s_namespace, secondaryBlob, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		Mock<IContentIdStore> secondary = new(MockBehavior.Strict);
		secondary.Setup(store => store.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()))
			.Returns((NamespaceId ns, ContentId id, CancellationToken token) => datastore.GetContentIdMappingsAsync(ns, id, token));
		GalileoContentIdStore combined = new(scylla, secondary.Object, Settings(), new RepairLogger<GalileoContentIdStore>(), telemetry.Telemetry, telemetry.Run);
		ContentIdResolver resolver = new(combined, blobs.Object);

		for (int attempt = 0; attempt < 2; attempt++)
		{
			CollectionAssert.AreEqual(new[] { secondaryBlob }, await resolver.ResolveAsync(s_namespace, contentId, mustBeContentId: true));
		}
		telemetry.AssertCounts("cid", s_namespace.ToString(), 2, 0, 0, 0);
		secondary.Verify(store => store.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()), Times.Exactly(2));
		secondary.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task ContentIdRepairCopiesOnlySelectedAvailableCandidateAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		ContentId contentId = new(new string('3', 40));
		BlobId missing = new(new string('2', 40));
		MemoryContentIdStore scylla = new();
		await scylla.PutAsync(s_namespace, contentId, [missing], 1, 10, CancellationToken.None);
		await scylla.PutAsync(s_namespace, contentId, [s_blob], 2, 10, CancellationToken.None);
		await scylla.PutAsync(s_namespace, contentId, [missing], 3, 10, CancellationToken.None);
		MemoryCachedContentIdStore cached = new(scylla, Mock.Of<IOptionsMonitor<MemoryCacheContentIdSettings>>(options => options.CurrentValue == new MemoryCacheContentIdSettings()));
		Mock<IContentIdStore> secondary = new(MockBehavior.Strict);
		secondary.Setup(store => store.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>())).Returns(Array.Empty<ContentIdMapping>().ToAsyncEnumerable());
		secondary.Setup(store => store.PutAsync(s_namespace, contentId, It.Is<BlobId[]>(ids => ids.SequenceEqual(new[] { s_blob })), 2, 0, CancellationToken.None)).Returns(Task.CompletedTask);
		Mock<IBlobService> blobs = new();
		blobs.Setup(store => store.ExistsAsync(s_namespace, s_blob, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		RepairLogger<GalileoContentIdStore> logger = new();
		GalileoContentIdStore combined = new(cached, secondary.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);
		ContentIdResolver resolver = new(combined, blobs.Object);

		ContentIdMapping[] candidates = await combined.GetContentIdMappingsAsync(s_namespace, contentId).ToArrayAsync();
		Assert.AreEqual(3, candidates.Length);
		Assert.AreEqual(0, telemetry.ScheduledCount, "Reading candidate metadata must not start a repair.");
		telemetry.AssertCounts("cid", s_namespace.ToString(), 1, 0, 0, 0);
		Assert.IsTrue((await cached.GetContentIdMappingsAsync(s_namespace, contentId, CancellationToken.None).ToArrayAsync()).All(mapping => mapping.OnResolved == null), "Repair notifications must not enter the Scylla metadata cache.");
		CollectionAssert.AreEqual(new[] { s_blob }, await resolver.ResolveAsync(s_namespace, contentId, mustBeContentId: true));
		await telemetry.DrainAsync();
		Assert.AreEqual(0, logger.NonErrors);
		Assert.AreEqual(0, logger.Errors);
		telemetry.AssertCounts("cid", s_namespace.ToString(), 2, 1, 1, 0);
		secondary.Verify(store => store.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()), Times.Exactly(2));
		secondary.Verify(store => store.PutAsync(s_namespace, contentId, It.Is<BlobId[]>(ids => ids.SequenceEqual(new[] { s_blob })), 2, 0, CancellationToken.None), Times.Once);
		secondary.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(false, false, false)]
	[DataRow(false, true, false)]
	[DataRow(false, true, true)]
	[DataRow(true, false, false)]
	[DataRow(true, true, false)]
	[DataRow(true, true, true)]
	public async Task ContentIdSelectionHonorsWriteOnlyAsync(bool writeOnly, bool primaryCandidate, bool primaryAvailable)
	{
		await using GalileoTelemetryCapture telemetry = new();
		ContentId contentId = new(new string('3', 40));
		BlobId secondaryBlob = new(new string('2', 40));
		Mock<IContentIdStore> scylla = new(MockBehavior.Strict), datastore = new(MockBehavior.Strict);
		ContentIdMapping[] primary = primaryCandidate ? [new ContentIdMapping(1, [s_blob])] : [];
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>())).Returns(primary.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()))
			.Returns(new[] { new ContentIdMapping(2, [secondaryBlob]) }.ToAsyncEnumerable());
		Mock<IBlobService> blobs = new(MockBehavior.Strict);
		blobs.Setup(b => b.ExistsAsync(s_namespace, s_blob, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(primaryAvailable);
		blobs.Setup(b => b.ExistsAsync(s_namespace, secondaryBlob, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Settings(writeOnly, repair: false), new RepairLogger<GalileoContentIdStore>(), telemetry.Telemetry, telemetry.Run);
		ContentIdResolver resolver = new(store, blobs.Object);

		BlobId[]? result = await resolver.ResolveAsync(s_namespace, contentId, mustBeContentId: true);

		if (primaryCandidate && primaryAvailable)
		{
			CollectionAssert.AreEqual(new[] { s_blob }, result);
		}
		else if (writeOnly)
		{
			Assert.IsNull(result, "Write-only mode must not resolve datastore-only content.");
		}
		else
		{
			CollectionAssert.AreEqual(new[] { secondaryBlob }, result);
		}
		telemetry.AssertCounts("cid", s_namespace.ToString(), !writeOnly && primaryCandidate ? 1 : 0, 0, 0, 0);
		scylla.Verify(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()), Times.Once);
		datastore.Verify(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()), writeOnly ? Times.Never() : Times.Once());
		datastore.VerifyNoOtherCalls();
		if (writeOnly)
		{
			blobs.Verify(b => b.ExistsAsync(s_namespace, secondaryBlob, null, false, It.IsAny<CancellationToken>()), Times.Never);
		}
	}

	[TestMethod]
	public async Task ContentIdWriteOnlyChangeDoesNotReuseSecondaryCandidatesAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		ContentId contentId = new(new string('3', 40));
		BlobId secondaryBlob = new(new string('2', 40));
		Mock<IContentIdStore> scylla = new(), datastore = new();
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()))
			.Returns(new[] { new ContentIdMapping(1, [s_blob]) }.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()))
			.Returns(new[] { new ContentIdMapping(2, [secondaryBlob]) }.ToAsyncEnumerable());
		Mock<IBlobService> blobs = new();
		blobs.Setup(b => b.ExistsAsync(s_namespace, secondaryBlob, null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		MemoryCachedContentIdStore cachedScylla = new(scylla.Object, Mock.Of<IOptionsMonitor<MemoryCacheContentIdSettings>>(s => s.CurrentValue == new MemoryCacheContentIdSettings()));
		Mock<IOptionsMonitor<GalileoSettings>> settings = new();
		settings.SetupGet(s => s.CurrentValue).Returns(new GalileoSettings { WriteOnly = false, Repair = false });
		GalileoContentIdStore store = new(cachedScylla, datastore.Object, settings.Object, new RepairLogger<GalileoContentIdStore>(), telemetry.Telemetry, telemetry.Run);
		ContentIdResolver resolver = new(store, blobs.Object);

		CollectionAssert.AreEqual(new[] { secondaryBlob }, await resolver.ResolveAsync(s_namespace, contentId, mustBeContentId: true));
		settings.SetupGet(s => s.CurrentValue).Returns(new GalileoSettings { WriteOnly = true, Repair = false });
		Assert.IsNull(await resolver.ResolveAsync(s_namespace, contentId, mustBeContentId: true));
		scylla.Verify(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()), Times.Once);
		datastore.Verify(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()), Times.Once);
		blobs.Verify(b => b.ExistsAsync(s_namespace, secondaryBlob, null, false, It.IsAny<CancellationToken>()), Times.Once);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ContentIdSelectionUsesWeightsAcrossStoresAsync(bool secondaryCheaper)
	{
		await using GalileoTelemetryCapture telemetry = new();
		ContentId contentId = new(new string('3', 40));
		BlobId secondaryBlob = new(new string('2', 40));
		Mock<IContentIdStore> scylla = new(), datastore = new();
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()))
			.Returns(new[] { new ContentIdMapping(10, [s_blob]) }.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()))
			.Returns(new[] { new ContentIdMapping(secondaryCheaper ? 1 : 20, [secondaryBlob]) }.ToAsyncEnumerable());
		Mock<IBlobService> blobs = new();
		blobs.Setup(b => b.ExistsAsync(s_namespace, It.IsAny<BlobId>(), null, false, It.IsAny<CancellationToken>())).ReturnsAsync(true);
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Settings(repair: false), new RepairLogger<GalileoContentIdStore>(), telemetry.Telemetry, telemetry.Run);
		ContentIdResolver resolver = new(store, blobs.Object);

		CollectionAssert.AreEqual(new[] { secondaryCheaper ? secondaryBlob : s_blob }, await resolver.ResolveAsync(s_namespace, contentId, mustBeContentId: true));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ContentIdSecondaryEnumerationFailureDoesNotRepairAsync(bool partialResult)
	{
		await using GalileoTelemetryCapture telemetry = new();
		ContentId contentId = new(new string('3', 40));
		Mock<IContentIdStore> scylla = new(MockBehavior.Strict), datastore = new(MockBehavior.Strict);
		ContentIdMapping primary = new(10, [s_blob]);
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>())).Returns(new[] { primary }.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>())).Returns(FailEnumerationAsync());
		RepairLogger<GalileoContentIdStore> logger = new();
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);

		CollectionAssert.AreEqual(new[] { primary }, await store.GetContentIdMappingsAsync(s_namespace, contentId).ToArrayAsync());
		Assert.AreEqual(1, logger.Errors);
		telemetry.AssertCounts("cid", s_namespace.ToString(), 0, 0, 0, 0);
		datastore.Verify(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()), Times.Once);
		datastore.VerifyNoOtherCalls();

		async IAsyncEnumerable<ContentIdMapping> FailEnumerationAsync()
		{
			await Task.Yield();
			if (partialResult)
			{
				yield return new ContentIdMapping(1, [new BlobId(new string('2', 40))]);
			}
			throw new InvalidOperationException("Secondary enumeration failed");
		}
	}

	[TestMethod]
	public async Task ContentIdCommonRepresentationDoesNotRepairAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		ContentId contentId = new(new string('3', 40));
		Mock<IContentIdStore> scylla = new(MockBehavior.Strict), datastore = new(MockBehavior.Strict);
		ContentIdMapping[] primary = [new(1, []), new(10, [s_blob]), new(20, [new BlobId(new string('2', 40))])];
		ContentIdMapping secondary = new(0, [s_blob]);
		scylla.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>())).Returns(primary.ToAsyncEnumerable());
		datastore.Setup(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>())).Returns(new[] { secondary }.ToAsyncEnumerable());
		RepairLogger<GalileoContentIdStore> logger = new();
		GalileoContentIdStore store = new(scylla.Object, datastore.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);

		CollectionAssert.AreEqual(primary.Append(secondary).ToArray(), await store.GetContentIdMappingsAsync(s_namespace, contentId).ToArrayAsync());
		telemetry.AssertCounts("cid", s_namespace.ToString(), 0, 0, 0, 0);
		Assert.AreEqual(0, logger.NonErrors);
		datastore.Verify(s => s.GetContentIdMappingsAsync(s_namespace, contentId, It.IsAny<CancellationToken>()), Times.Once);
		datastore.VerifyNoOtherCalls();
	}

	[TestMethod]
	public async Task IncompleteReferenceStateDoesNotTriggerRepairAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new Mock<IReferencesStore>();
		Mock<IReferencesStore> datastore = new Mock<IReferencesStore>(MockBehavior.Strict);
		RefRecord record = new RefRecord(s_namespace, s_bucket, s_ref, DateTime.UtcNow, null, s_blob, true);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>())).ReturnsAsync(record);
		datastore.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()))
			.ThrowsAsync(new Jupiter.DataStore.PartitionStateIncompleteException(Jupiter.DataStore.TableType.Ref, new Jupiter.DataStore.KeyspaceId("test"), "prefix"));
		GalileoReferencesStore store = new GalileoReferencesStore(scylla.Object, datastore.Object, Settings(), new RepairLogger<GalileoReferencesStore>(), telemetry.Telemetry, telemetry.Run);

		Assert.AreSame(record, await store.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None));
		telemetry.AssertCounts("ref", s_namespace.ToString(), 0, 0, 0, 0);
		datastore.Verify(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.All, IReferencesStore.OperationFlags.None, It.IsAny<CancellationToken>()), Times.Once);
		datastore.VerifyNoOtherCalls();
	}

	[TestMethod]
	[DataRow(true, true, false)]
	[DataRow(false, true, false)]
	[DataRow(true, false, false)]
	[DataRow(true, true, true)]
	public async Task FinalizationMismatchRepairsCurrentScyllaStateInBackgroundAsync(bool finalized, bool inlinePayload, bool failRepair)
	{
		await using GalileoTelemetryCapture telemetry = new();
		using AmbientRequest requestContext = new();
		using BlockingRepair repair = new(failRepair);
		using CancellationTokenSource request = new();
		RepairLogger<GalileoReferencesStore> logger = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		BlobId currentHash = new(new string('3', 40));
		byte[]? payload = inlinePayload ? [1, 2, 3] : null;
		RefRecord current = new(s_namespace, s_bucket, s_ref, DateTime.UtcNow, payload, currentHash, finalized);
		TaskCompletionSource<RefWriteResult> primaryFinalize = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource readStarted = new(TaskCreationOptions.RunContinuationsAsynchronously);
		TaskCompletionSource<RefRecord?> currentRecord = new(TaskCreationOptions.RunContinuationsAsynchronously);
		scylla.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, request.Token)).Returns(primaryFinalize.Task);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.IncludePayload, IReferencesStore.OperationFlags.BypassCache, CancellationToken.None))
			.Returns(() =>
			{
				Assert.IsNull(requestContext.Accessor.HttpContext);
				readStarted.TrySetResult();
				return currentRecord.Task;
			});
		datastore.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, request.Token))
			.ThrowsAsync(new ObjectHashMismatchException(s_namespace, s_bucket, s_ref, s_blob, new BlobId(new string('2', 40))));
		datastore.Setup(s => s.PutAsync(s_namespace, s_bucket, s_ref, currentHash, It.Is<byte[]>(bytes => bytes.SequenceEqual(payload ?? Array.Empty<byte>())), finalized, true, CancellationToken.None))
			.Returns(() => repair.Run(CancellationToken.None));
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);
		Task<RefWriteResult> finalize = store.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, request.Token);
		try
		{
			Assert.AreEqual(0, telemetry.ScheduledCount, "Repair must wait for authoritative finalization.");
			primaryFinalize.SetResult(RefWriteResult.Complete);
			Assert.AreSame(RefWriteResult.Complete, await finalize.WaitAsync(s_timeout));
			await readStarted.Task.WaitAsync(s_timeout);
			Assert.IsFalse(telemetry.IsCompleted, "The response must not wait for the authoritative repair read.");
			Assert.AreSame(requestContext.Context, requestContext.Accessor.HttpContext);
			await request.CancelAsync();
			currentRecord.SetResult(current);
			await repair.Started.Task.WaitAsync(s_timeout);
			Assert.IsNull(repair.HttpContext);
			Assert.IsFalse(repair.Token.CanBeCanceled);
			Assert.IsFalse(telemetry.IsCompleted, "The response must not wait for the repair write.");
		}
		finally
		{
			primaryFinalize.TrySetResult(RefWriteResult.Complete);
			currentRecord.TrySetResult(current);
			repair.Release();
			await telemetry.DrainAsync();
		}
		telemetry.AssertCounts("ref", s_namespace.ToString(), 1, 1, failRepair ? 0 : 1, failRepair ? 1 : 0);
		Assert.AreEqual(failRepair ? 1 : 0, logger.Errors);
		Assert.AreEqual(0, logger.NonErrors);
		scylla.VerifyAll();
		datastore.VerifyAll();
	}

	[TestMethod]
	[DataRow(false, 0)]
	[DataRow(true, 1)]
	[DataRow(true, 2)]
	[DataRow(true, 3)]
	public async Task FinalizationMismatchHonorsRepairSettingAndPrimaryOutcomeAsync(bool repairEnabled, int primaryOutcome)
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		RefWriteResult result = primaryOutcome == 1 ? new(new ContentHash[] { s_blob }) : RefWriteResult.Complete;
		Exception failure = primaryOutcome == 3 ? new OperationCanceledException() : new InvalidOperationException("Scylla failed");
		scylla.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, CancellationToken.None))
			.Returns(primaryOutcome >= 2 ? Task.FromException<RefWriteResult>(failure) : Task.FromResult(result));
		datastore.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, CancellationToken.None))
			.ThrowsAsync(new ObjectHashMismatchException(s_namespace, s_bucket, s_ref, s_blob, new BlobId(new string('2', 40))));
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Settings(repair: repairEnabled), new RepairLogger<GalileoReferencesStore>(), telemetry.Telemetry, telemetry.Run);
		if (primaryOutcome >= 2)
		{
			Exception observed = await Assert.ThrowsAsync<Exception>(() => store.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob));
			Assert.AreSame(failure, observed);
		}
		else
		{
			Assert.AreSame(result, await store.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob));
		}
		Assert.AreEqual(0, telemetry.ScheduledCount);
		telemetry.AssertCounts("ref", s_namespace.ToString(), 1, 0, 0, 0);
		scylla.VerifyAll();
		datastore.VerifyAll();
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task FinalizationRepairDoesNotWriteWhenScyllaIsMissingOrUnavailableAsync(bool missing)
	{
		await using GalileoTelemetryCapture telemetry = new();
		RepairLogger<GalileoReferencesStore> logger = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		scylla.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, CancellationToken.None)).ReturnsAsync(RefWriteResult.Complete);
		scylla.Setup(s => s.TryGetAsync(s_namespace, s_bucket, s_ref, IReferencesStore.FieldFlags.IncludePayload, IReferencesStore.OperationFlags.BypassCache, CancellationToken.None))
			.Returns(missing ? Task.FromResult<RefRecord?>(null) : Task.FromException<RefRecord?>(new InvalidOperationException("Scylla unavailable")));
		datastore.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, CancellationToken.None))
			.ThrowsAsync(new ObjectHashMismatchException(s_namespace, s_bucket, s_ref, s_blob, new BlobId(new string('2', 40))));
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Settings(), logger, telemetry.Telemetry, telemetry.Run);
		Assert.AreSame(RefWriteResult.Complete, await store.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob));
		await telemetry.DrainAsync();
		telemetry.AssertCounts("ref", s_namespace.ToString(), 1, 1, missing ? 1 : 0, missing ? 0 : 1);
		Assert.AreEqual(missing ? 0 : 1, logger.Errors);
		datastore.Verify(s => s.PutAsync(It.IsAny<NamespaceId>(), It.IsAny<BucketId>(), It.IsAny<RefId>(), It.IsAny<BlobId>(), It.IsAny<byte[]>(), It.IsAny<bool>(), It.IsAny<bool>(), It.IsAny<CancellationToken>()), Times.Never);
	}

	[TestMethod]
	public async Task SuccessfulFinalizationDoesNotScheduleRepairAsync()
	{
		await using GalileoTelemetryCapture telemetry = new();
		Mock<IReferencesStore> scylla = new(MockBehavior.Strict);
		Mock<IReferencesStore> datastore = new(MockBehavior.Strict);
		scylla.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, CancellationToken.None)).ReturnsAsync(RefWriteResult.Complete);
		datastore.Setup(s => s.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob, CancellationToken.None)).ReturnsAsync(RefWriteResult.Complete);
		GalileoReferencesStore store = new(scylla.Object, datastore.Object, Settings(), new RepairLogger<GalileoReferencesStore>(), telemetry.Telemetry, telemetry.Run);
		Assert.AreSame(RefWriteResult.Complete, await store.FinalizeAsync(s_namespace, s_bucket, s_ref, s_blob));
		Assert.AreEqual(0, telemetry.ScheduledCount);
		telemetry.AssertCounts("ref", s_namespace.ToString(), 0, 0, 0, 0);
	}

	private static IOptionsMonitor<GalileoSettings> Settings(bool writeOnly = false, bool repair = true)
	{
		return Mock.Of<IOptionsMonitor<GalileoSettings>>(s => s.CurrentValue == new GalileoSettings { Repair = repair, WriteOnly = writeOnly });
	}

	private static async IAsyncEnumerable<ContentIdMapping> GetMappingsAsync(Task available, BlobId[] blobs, [EnumeratorCancellation] CancellationToken cancellationToken)
	{
		await available.WaitAsync(cancellationToken);
		cancellationToken.ThrowIfCancellationRequested();
		yield return new ContentIdMapping(123, blobs);
		yield return new ContentIdMapping(456, blobs);
	}

	private sealed class AmbientRequest : IDisposable
	{
		public HttpContextAccessor Accessor { get; } = new();
		public HttpContext Context { get; } = new DefaultHttpContext();

		public AmbientRequest()
		{
			Accessor.HttpContext = Context;
		}

		public void Dispose() => Accessor.HttpContext = null;
	}

	private sealed class BlockingRepair : IDisposable
	{
		private readonly ManualResetEventSlim _release = new ManualResetEventSlim();
		private readonly bool _fail;

		public BlockingRepair(bool fail)
		{
			_fail = fail;
		}

		public TaskCompletionSource Started { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
		public CancellationToken Token { get; private set; }
		public HttpContext? HttpContext { get; private set; }

		public Task Run(CancellationToken token)
		{
			Token = token;
			HttpContext = new HttpContextAccessor().HttpContext;
			Started.TrySetResult();
			// Block before returning a Task to cover synchronous work in DataStore writes too.
			if (!_release.Wait(s_timeout, CancellationToken.None))
			{
				throw new TimeoutException("The request waited for the repair.");
			}
			token.ThrowIfCancellationRequested();
			return _fail ? Task.FromException(new InvalidOperationException("Repair failed")) : Task.CompletedTask;
		}

		public void Release() => _release.Set();
		public void Dispose() => _release.Dispose();
	}

	private sealed class RepairLogger<T> : ILogger<T>
	{
		public int Errors { get; private set; }
		public int NonErrors { get; private set; }

		public IDisposable? BeginScope<TState>(TState state) where TState : notnull => null;
		public bool IsEnabled(LogLevel logLevel) => true;

		public void Log<TState>(LogLevel logLevel, EventId eventId, TState state, Exception? exception, Func<TState, Exception?, string> formatter)
		{
			if (logLevel == LogLevel.Error)
			{
				Errors++;
			}
			else
			{
				NonErrors++;
			}
		}
	}
}
