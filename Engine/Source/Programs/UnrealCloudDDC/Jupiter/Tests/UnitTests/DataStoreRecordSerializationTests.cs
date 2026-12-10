// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.IO;
using EpicGames.Serialization;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests;

[TestClass]
public class DataStoreRecordSerializationTests
{
	[TestMethod]
	[DataRow(null)]
	[DataRow("202610231200")]
	[DataRow("1792756800")]
	public void ReplicationCheckpointsPreserveCursorAndReset(string? lastBucket)
	{
		DataStoreImportReceipt checkpoint = new() { IsCheckpoint = true, LastBucket = lastBucket, WriteId = Guid.NewGuid() };
		byte[] bytes = DataStoreImportReceipt.Serialize(checkpoint);
		DataStoreImportReceipt.Deserialize(bytes, out DataStoreImportReceipt decoded);
		Assert.AreEqual(checkpoint, decoded);
		for (int length = 0; length < bytes.Length; length++)
		{
			byte[] truncated = bytes.AsSpan(0, length).ToArray();
			Assert.ThrowsExactly<InvalidDataException>(() => DataStoreImportReceipt.Deserialize(truncated, out _));
		}
	}

	[TestMethod]
	public void SegmentCompletionReceiptRetainsOneByteEncoding()
	{
		byte[] bytes = DataStoreImportReceipt.Serialize(new());
		CollectionAssert.AreEqual(new byte[] { 1 }, bytes);
		DataStoreImportReceipt.Deserialize(bytes, out DataStoreImportReceipt decoded);
		Assert.IsFalse(decoded.IsCheckpoint);
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreImportReceipt.Deserialize(new byte[] { 1, 0 }, out _));
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreImportReceipt.Deserialize(new byte[] { 3 }, out _));
	}

	[TestMethod]
	public void CheckpointIdentityScopesSourceNamespaceNameAndKind()
	{
		ReplicationStateKey key = new(new("namespace"), "replicator", ReplicatorVersion.DataStore, "source");
		Assert.AreNotEqual(key.Key, (key with { Source = "other" }).Key);
		Assert.AreNotEqual(key.Key, (key with { Namespace = new("other") }).Key);
		Assert.AreNotEqual(key.Key, (key with { Name = "other" }).Key);
		Assert.AreNotEqual(key.Key, (key with { Version = ReplicatorVersion.Blobs }).Key);
		Assert.IsTrue(DataStoreImportReceipt.IsCheckpointPartition(TableType.ImportReceipt, key.Prefix));
		Assert.IsFalse(DataStoreImportReceipt.IsCheckpointPartition(TableType.Ref, key.Prefix));
		Assert.IsFalse(DataStoreImportReceipt.IsCheckpointPartition(TableType.ImportReceipt, "ab"));
	}

	private static readonly BlobId s_hash = BlobId.FromBlob(new byte[] { 1, 2, 3 });
	private static readonly DataStoreMergeMetadata s_metadata = new DataStoreMergeMetadata(new CbObjectId(1, 2, 3), 123, false, true);

	[TestMethod]
	public void LegacyRecordSerializersPreserveExactBytes()
	{
		byte[] expected = new byte[27];
		s_hash.AsIoHash().CopyTo(expected);
		BinaryPrimitives.WriteInt32LittleEndian(expected.AsSpan(20), 3);
		new byte[] { 1, 2, 3 }.CopyTo(expected, 24);
		DataStoreRefRecord original = new DataStoreRefRecord(s_hash, new byte[] { 1, 2, 3 });
		CollectionAssert.AreEqual(expected, DataStoreRefRecord.Serialize(original));
		DataStoreRefRecord.Deserialize(expected, out DataStoreRefRecord decoded);
		CollectionAssert.AreEqual(expected, DataStoreRefRecord.Serialize(decoded));
		Assert.AreEqual(default(DataStoreMergeMetadata), decoded.Metadata);

		byte[] expectedCid = expected.AsSpan(0, 24).ToArray();
		DataStoreCidRecord cid = new DataStoreCidRecord(s_hash) { Weight = 3 };
		CollectionAssert.AreEqual(expectedCid, DataStoreCidRecord.Serialize(cid));
		DataStoreCidRecord.Deserialize(expectedCid, out DataStoreCidRecord decodedCid);
		CollectionAssert.AreEqual(expectedCid, DataStoreCidRecord.Serialize(decodedCid));
		Assert.AreEqual(cid, decodedCid);
	}

	[TestMethod]
	public void CidDecoderRejectsIncompleteAndExtendedRecords()
	{
		for (int length = 0; length <= DataStoreCidRecord.SerializedLength + 1; length++)
		{
			if (length != DataStoreCidRecord.SerializedLength)
			{
				Assert.ThrowsExactly<InvalidDataException>(() => DataStoreCidRecord.Deserialize(new byte[length], out _));
			}
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public void RefMetadataAndPayloadRoundTripThroughNormalSerializer(bool legacyMutation)
	{
		DataStoreRefRecord original = new DataStoreRefRecord(s_hash, new byte[] { 1, 2, 3 })
		{
			Metadata = legacyMutation ? s_metadata with { MutationId = CbObjectId.Zero } : s_metadata,
		};
		byte[] bytes = DataStoreRefRecord.Serialize(original);
		Assert.AreEqual(49, bytes.Length);
		Assert.AreEqual(~3, BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(20)));
		DataStoreRefRecord.Deserialize(bytes, out DataStoreRefRecord decoded);
		Assert.AreEqual(original.Metadata, decoded.Metadata);
		Assert.AreEqual(original.BlobHash, decoded.BlobHash);
		CollectionAssert.AreEqual(original.Blob, decoded.Blob);
		CollectionAssert.AreEqual(bytes, DataStoreRefRecord.Serialize(decoded));

		DataStoreRefRecord projected = DataStoreRefRecord.DeserializeMetadata(bytes.AsSpan(0, 46), bytes.Length);
		Assert.AreEqual(decoded.Metadata, projected.Metadata);
		Assert.AreEqual(decoded.BlobHash, projected.BlobHash);
		Assert.AreEqual(0, projected.Blob.Length);
		Assert.IsFalse(DataStoreRefRecord.Merge(projected, decoded).WriteRequired);
		Assert.ThrowsExactly<InvalidOperationException>(() => DataStoreRefRecord.Serialize(projected));
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public void NativeHeaderProjectionRequiresLoadingMergeMetadata(bool hasInlinePayload)
	{
		DataStoreRefRecord original = new DataStoreRefRecord(s_hash, hasInlinePayload ? new byte[] { 1 } : Array.Empty<byte>()) { Metadata = s_metadata };
		byte[] bytes = DataStoreRefRecord.Serialize(original);
		Assert.AreEqual(24, DataStoreRefRecord.PayloadHeaderLength);
		DataStoreRefRecord projected = DataStoreRefRecord.DeserializeMetadata(bytes.AsSpan(0, 24), bytes.Length);
		Assert.AreEqual(original.BlobHash, projected.BlobHash);
		Assert.ThrowsExactly<InvalidOperationException>(() =>
		{
			_ = projected.Metadata;
		});
		Assert.ThrowsExactly<InvalidOperationException>(() => DataStoreRefRecord.Merge(projected, original));
		Assert.ThrowsExactly<InvalidOperationException>(() => DataStoreRefRecord.Merge(original, projected));
		Assert.ThrowsExactly<InvalidOperationException>(() => DataStoreRefRecord.Serialize(projected));
		DataStoreRefRecord.Deserialize(bytes, out DataStoreRefRecord loaded);
		Assert.AreEqual(original.Metadata, loaded.Metadata);
		Assert.IsFalse(DataStoreRefRecord.Merge(loaded, original).WriteRequired);
	}

	[TestMethod]
	public void RefTombstonesRoundTripWithoutLivePayload()
	{
		DataStoreMergeMetadata deleted = s_metadata with { IsDeleted = true, IsFinalized = false };
		DataStoreRefRecord original = new DataStoreRefRecord { Blob = Array.Empty<byte>(), Metadata = deleted };
		byte[] bytes = DataStoreRefRecord.Serialize(original);
		DataStoreRefRecord.Deserialize(bytes, out DataStoreRefRecord decoded);
		Assert.AreEqual(deleted, decoded.Metadata);
		Assert.AreEqual(original.BlobHash, decoded.BlobHash);
		Assert.AreEqual(0, decoded.Blob.Length);
		DataStoreRefRecord projected = DataStoreRefRecord.DeserializeMetadata(bytes, bytes.Length);
		CollectionAssert.AreEqual(bytes, DataStoreRefRecord.Serialize(projected));
	}

	[TestMethod]
	public void RefDecoderRejectsMalformedLengthsAndMetadata()
	{
		byte[] bytes = DataStoreRefRecord.Serialize(new DataStoreRefRecord(s_hash, new byte[] { 1 }) { Metadata = s_metadata });
		DataStoreRefRecord.Deserialize(Array.Empty<byte>(), out DataStoreRefRecord legacyDeletion);
		Assert.IsTrue(legacyDeletion.Metadata.IsLegacy && legacyDeletion.Metadata.IsDeleted);
		for (int length = 1; length < bytes.Length; length++)
		{
			byte[] truncated = bytes.AsSpan(0, length).ToArray();
			Assert.ThrowsExactly<InvalidDataException>(() => DataStoreRefRecord.Deserialize(truncated, out _));
		}

		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreRefRecord.Deserialize(new byte[25], out _));
		foreach (int encodedLength in new int[] { int.MaxValue, int.MinValue, ~2 })
		{
			BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(20), encodedLength);
			Assert.ThrowsExactly<InvalidDataException>(() => DataStoreRefRecord.Deserialize(bytes, out _));
		}
		BinaryPrimitives.WriteInt32LittleEndian(bytes.AsSpan(20), ~1);
		bytes[24] = 2;
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreRefRecord.Deserialize(bytes, out _));
		bytes[24] = 1;
		bytes[25] = 4;
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreRefRecord.Deserialize(bytes, out _));
		bytes[25] = 1;
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreRefRecord.Deserialize(bytes, out _), "A tombstone must not contain a payload.");
	}
}
