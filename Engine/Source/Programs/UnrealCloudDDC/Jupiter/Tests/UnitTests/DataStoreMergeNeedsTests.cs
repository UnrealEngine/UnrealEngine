// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics.Metrics;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.Extensions.Options;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using Moq;
using OpenTelemetry.Trace;

namespace Jupiter.Tests;

/// <summary>Exercise ObjectService needs handling with a record-backed Ref writer.</summary>
[TestClass]
public class DataStoreMergeNeedsTests
{
	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public async Task ObservedFinalizationOnReplacementStillResolvesSubmittedPayloadNeedsAsync(bool missingContentId)
	{
		NamespaceId ns = new NamespaceId("merge-needs");
		BucketId bucket = new BucketId("bucket");
		RefId key = RefId.FromName("key");
		BlobId missing = BlobId.FromBlob(new byte[] { 1 });
		CbObject original = CbObject.Empty;
		BlobId originalHash = BlobId.FromBlob(original.GetView().ToArray());
		CbObject replacement = CbObject.Build(writer => writer.WriteBinaryAttachment("attachment", missing.AsIoHash()));
		BlobId replacementHash = BlobId.FromBlob(replacement.GetView().ToArray());
		DataStoreRefRecord resident = new DataStoreRefRecord { BlobHash = originalHash.AsIoHash(), Blob = original.GetView().ToArray(), Metadata = new DataStoreMergeMetadata(new CbObjectId(1, 0, 0), 1, false, true) };
		Mock<IReferencesStore> store = new Mock<IReferencesStore>();
		store.Setup(s => s.PutAsync(ns, bucket, key, replacementHash, It.IsAny<byte[]>(), false, true, It.IsAny<CancellationToken>()))
			.Callback<NamespaceId, BucketId, RefId, BlobId, byte[], bool, bool, CancellationToken>((_, _, _, hash, bytes, finalized, _, _) =>
			{
				DataStoreRefRecord incoming = new DataStoreRefRecord { BlobHash = hash.AsIoHash(), Blob = bytes, Metadata = new DataStoreMergeMetadata(new CbObjectId(2, 0, 0), 2, false, finalized) };
				incoming = DataStoreRefRecord.WithFinalization(incoming, resident.Metadata.IsFinalized);
				resident = DataStoreRefRecord.Merge(resident, incoming).Record;
			})
			.Returns(Task.CompletedTask);
		store.Setup(s => s.TryGetAsync(ns, bucket, key, It.IsAny<IReferencesStore.FieldFlags>(), It.IsAny<IReferencesStore.OperationFlags>(), It.IsAny<CancellationToken>()))
			.ReturnsAsync(() => new RefRecord(ns, bucket, key, DateTime.UtcNow, resident.Blob, BlobId.FromIoHash(resident.BlobHash), resident.Metadata.IsFinalized));
		store.Setup(s => s.FinalizeAsync(ns, bucket, key, replacementHash, It.IsAny<CancellationToken>())).ReturnsAsync(RefWriteResult.Complete);
		Mock<IReferenceResolver> resolver = new Mock<IReferenceResolver>();
		bool dependencyAvailable = false;
		resolver.Setup(r => r.ResolveReferencesAsync(ns, It.IsAny<CbObject>(), It.IsAny<CancellationToken>()))
			.Callback<NamespaceId, CbObject, CancellationToken>((_, payload, _) => CollectionAssert.AreEqual(replacement.GetView().ToArray(), payload.GetView().ToArray()))
			.Returns(() => ResolveAsync(dependencyAvailable, missingContentId, missing));
		UnrealCloudDDCSettings settings = new UnrealCloudDDCSettings
		{
			EnableBucketStatsTracking = false,
			EnableInlineSmallBlobs = true,
			EnableForceSubmitRefBlobToBlobStore = false,
			RefFinalizeResolveMaxParallel = 1,
		};
		using Meter meter = new Meter("merge-needs");
		ObjectService service = new ObjectService(new RequestTiming(), store.Object, Mock.Of<IBlobService>(), resolver.Object,
			Mock.Of<IReplicationLog>(), Mock.Of<IBlobIndex>(), Mock.Of<ILastAccessTracker<LastAccessRecord>>(),
			TracerProvider.Default.GetTracer("merge-needs"), Mock.Of<IOptionsMonitor<UnrealCloudDDCSettings>>(options => options.CurrentValue == settings), meter);

		RefWriteResult result = await service.PutAsync(ns, bucket, key, replacementHash, replacement, allowOverwrite: true);
		Assert.IsFalse(result.IsComplete);
		Assert.AreEqual(1, result.Needs.Length);
		Assert.AreEqual(missing.ToString(), result.Needs[0].ToString());
		Assert.AreEqual(replacementHash.AsIoHash(), resident.BlobHash);
		Assert.IsTrue(resident.Metadata.IsFinalized);
		store.Verify(s => s.FinalizeAsync(ns, bucket, key, replacementHash, It.IsAny<CancellationToken>()), Times.Never);

		await Assert.ThrowsExactlyAsync<ObjectHashMismatchException>(() => service.FinalizeAsync(ns, bucket, key, originalHash));
		resolver.Verify(r => r.ResolveReferencesAsync(ns, It.IsAny<CbObject>(), It.IsAny<CancellationToken>()), Times.Once);
		dependencyAvailable = true;
		DataStoreMergeMetadata beforeFinalize = resident.Metadata;
		RefWriteResult completed = await service.FinalizeAsync(ns, bucket, key, replacementHash);
		Assert.IsTrue(completed.IsComplete);
		Assert.AreEqual(beforeFinalize, resident.Metadata);
		store.Verify(s => s.FinalizeAsync(ns, bucket, key, replacementHash, It.IsAny<CancellationToken>()), Times.Once);
	}

	private static async IAsyncEnumerable<ReferenceResolutionItem> ResolveAsync(bool available, bool contentId, BlobId dependency)
	{
		await Task.Yield();
		yield return available ? ReferenceResolutionItem.Found(dependency)
			: contentId ? ReferenceResolutionItem.Missing(ContentId.FromBlobIdentifier(dependency)) : ReferenceResolutionItem.Missing(dependency);
	}
}
