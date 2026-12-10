// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.IO;
using EpicGames.Core;
using EpicGames.Serialization;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests;

[TestClass]
public class DataStoreRecordMergeTests
{
	private static readonly IoHash s_payloadA = IoHash.Compute(new byte[] { 1 });
	private static readonly IoHash s_payloadB = IoHash.Compute(new byte[] { 2 });
	private static readonly DateTime s_now = new DateTime(2026, 10, 23, 0, 0, 0, DateTimeKind.Utc);

	[TestMethod]
	public void RecordsDeclareTheirMergeSemantics()
	{
		Assert.AreEqual(DataStoreMergeCapabilities.Mutation | DataStoreMergeCapabilities.Freshness | DataStoreMergeCapabilities.StickyFinalization, Capabilities<DataStoreRefRecord>());
		Assert.AreEqual(DataStoreMergeCapabilities.InsertOnly, Capabilities<DataStoreCidRecord>());
		Assert.AreEqual(DataStoreMergeCapabilities.None, Capabilities<DataStoreBlobRecord>());
		Assert.ThrowsExactly<NotSupportedException>(() => Merge<DataStoreBlobRecord>(null, default));

	}

	[TestMethod]
	public void CidMergingInsertsMissingRecordsAndKeepsExistingMappings()
	{
		DataStoreCidRecord first = new() { Blob = s_payloadA, Weight = 1 };
		DataStoreCidRecord other = new() { Blob = s_payloadB, Weight = 2 };
		Assert.AreEqual(new DataStoreMergeResult<DataStoreCidRecord>(first, true), Merge<DataStoreCidRecord>(null, first));
		Assert.AreEqual(new DataStoreMergeResult<DataStoreCidRecord>(first, false), Merge(first, first));
		Assert.AreEqual(new DataStoreMergeResult<DataStoreCidRecord>(first, false), Merge(first, other));
		Assert.AreEqual(24, DataStoreCidRecord.Serialize(first).Length);
	}

	[TestMethod]
	public void DifferentContentMutationsDifferButRetriesAndRefreshKeepTheirMutation()
	{
		DataStoreRefRecord first = new DataStoreRefRecord { BlobHash = s_payloadA, Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.CreateMutation(s_now) };
		DataStoreRefRecord second = new DataStoreRefRecord { BlobHash = s_payloadB, Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.CreateMutation(s_now) };
		Assert.AreNotEqual(first.Metadata.MutationId, second.Metadata.MutationId);
		Assert.IsTrue(Merge(first, second).WriteRequired);
		Assert.IsFalse(Merge(second, second).WriteRequired);

		DataStoreRefRecord refreshed = second with { Metadata = second.Metadata.Refresh(s_now.AddMinutes(5)) };
		Assert.AreEqual(second.Metadata.MutationId, refreshed.Metadata.MutationId);
		Assert.IsTrue(Merge(second, refreshed).WriteRequired);
		Assert.AreEqual(refreshed, Merge(second, refreshed).Record);
		Assert.IsFalse(Merge(refreshed, second).WriteRequired);
		Assert.AreEqual(refreshed.Metadata, refreshed.Metadata.Refresh(s_now));
	}

	[TestMethod]
	public void NewerMutationWinsEvenWhenOldPayloadHasLaterUse()
	{
		DataStoreRefRecord old = Ref(1, s_payloadA, freshness: 100);
		DataStoreRefRecord newer = Ref(2, s_payloadB, freshness: 10);
		Assert.AreEqual(newer, Merge(old, newer).Record);
		Assert.AreEqual(newer, Merge(newer, old).Record);
		Assert.IsFalse(Merge(newer, old).WriteRequired);
	}

	[TestMethod]
	public void IdenticalPayloadAcrossMutationsDoesNotTransferOldUse()
	{
		DataStoreRefRecord old = Ref(1, s_payloadA, freshness: 100);
		DataStoreRefRecord newer = Ref(2, s_payloadA, freshness: 10);
		Assert.AreEqual(newer, Merge(old, newer).Record);
		Assert.IsFalse(Merge(newer, old).WriteRequired);
	}

	[TestMethod]
	public void SameSecondVersionsUseSerialThenRunOrdering()
	{
		DataStoreRefRecord current = Ref(1, s_payloadA) with { Metadata = new DataStoreMergeMetadata(new CbObjectId(1, 2, 3), 1, false, false) };
		DataStoreRefRecord nextRun = current with { Metadata = current.Metadata with { MutationId = new CbObjectId(1, 2, 4) } };
		DataStoreRefRecord nextSerial = current with { Metadata = current.Metadata with { MutationId = new CbObjectId(1, 3, 0) } };
		Assert.AreEqual(nextRun, Merge(current, nextRun).Record);
		Assert.AreEqual(nextSerial, Merge(nextRun, nextSerial).Record);
	}

	[TestMethod]
	public void FinalizedOlderMutationDoesNotChangeNewerMutation()
	{
		DataStoreRefRecord old = Ref(1, s_payloadA, freshness: 100, finalized: true) with { Blob = new byte[] { 1 } };
		DataStoreRefRecord newer = Ref(2, s_payloadB, freshness: 10) with { Blob = new byte[] { 2 } };
		DataStoreRefRecord expected = newer;
		DataStoreMergeResult<DataStoreRefRecord> forward = Merge(old, newer);
		DataStoreMergeResult<DataStoreRefRecord> reverse = Merge(newer, old);
		Assert.AreEqual(expected, forward.Record);
		Assert.AreEqual(expected, reverse.Record);
		Assert.AreSame(newer.Blob, forward.Record.Blob);
		Assert.AreSame(newer.Blob, reverse.Record.Blob);
		Assert.IsTrue(forward.WriteRequired);
		Assert.IsFalse(reverse.WriteRequired);
		Assert.IsFalse(Merge(expected, old).WriteRequired);
	}

	[TestMethod]
	public void IndependentPayloadBuffersAndLegacyFramingDoNotCauseWrites()
	{
		DataStoreRefRecord current = Ref(1, s_payloadA) with { Blob = new byte[] { 1 } };
		DataStoreRefRecord incoming = current with { Blob = new byte[] { 1 } };
		DataStoreMergeResult<DataStoreRefRecord> merged = Merge(current, incoming);
		Assert.IsFalse(merged.WriteRequired);
		Assert.AreSame(current.Blob, merged.Record.Blob);

		DataStoreRefRecord legacy = new DataStoreRefRecord { BlobHash = s_payloadA, Blob = new byte[] { 1 } };
		DataStoreRefRecord forwarded = legacy with { Metadata = default, Blob = new byte[] { 1 } };
		Assert.IsFalse(Merge(legacy, forwarded).WriteRequired);
		CollectionAssert.AreEqual(DataStoreRefRecord.Serialize(legacy), DataStoreRefRecord.Serialize(Merge(legacy, forwarded).Record));
	}

	[TestMethod]
	public void InitialUnfinalizedStateAndSameMutationFinalizationArePreserved()
	{
		DataStoreRefRecord initial = Ref(1, s_payloadA);
		Assert.AreEqual(initial, Merge(null, initial).Record);
		Assert.IsTrue(Merge(null, initial).WriteRequired);
		DataStoreRefRecord finalized = initial with { Metadata = initial.Metadata with { IsFinalized = true } };
		Assert.AreEqual(finalized, Merge(initial, finalized).Record);
		Assert.IsFalse(Merge(finalized, initial).WriteRequired);
		Assert.AreEqual(initial.Metadata.MutationId, finalized.Metadata.MutationId);
		Assert.AreEqual(initial.Metadata.FreshnessUtcTicks, finalized.Metadata.FreshnessUtcTicks);
	}

	[TestMethod]
	public void WinningDeleteClearsFinalizationAndRecreationDoesNotInheritIt()
	{
		DataStoreRefRecord live = Ref(1, s_payloadA, finalized: true);
		DataStoreRefRecord deleted = Ref(2, default, deleted: true);
		Assert.AreEqual(deleted, Merge(live, deleted).Record);
		Assert.IsFalse(Merge(deleted, live).WriteRequired);
		DataStoreRefRecord recreated = Ref(3, s_payloadB);
		Assert.AreEqual(recreated, Merge(deleted, recreated).Record);
		Assert.IsFalse(Merge(recreated, deleted).WriteRequired);
		Assert.IsTrue(Merge(null, deleted).WriteRequired);
		Assert.ThrowsExactly<InvalidOperationException>(() => deleted.Metadata.Refresh(s_now));
	}

	[TestMethod]
	public void OlderFinalizationDoesNotFinalizeRecreatedMutation()
	{
		DataStoreRefRecord old = Ref(1, s_payloadA, finalized: true);
		DataStoreRefRecord recreated = Ref(3, s_payloadB);
		DataStoreRefRecord merged = Merge(recreated, old).Record;
		Assert.AreEqual(recreated.BlobHash, merged.BlobHash);
		Assert.IsFalse(merged.Metadata.IsFinalized, "Finalization belongs to the selected mutation.");
	}

	[TestMethod]
	public void NativeMergesAreAssociativeAcrossDeletionAndFinalization()
	{
		DataStoreRefRecord[] records =
		{
			Ref(1, s_payloadA, finalized: true), Ref(1, s_payloadA, freshness: 100),
			Ref(2, default, deleted: true), Ref(3, s_payloadB),
			Ref(3, s_payloadB, finalized: true), Ref(3, s_payloadB, freshness: 100),
		};
		foreach (DataStoreRefRecord first in records)
		{
			foreach (DataStoreRefRecord second in records)
			{
				foreach (DataStoreRefRecord third in records)
				{
					Assert.AreEqual(Merge(Merge(first, second).Record, third).Record,
						Merge(first, Merge(second, third).Record).Record);
				}
			}
		}
	}

	[TestMethod]
	public void EqualNativeMutationWithDifferentPayloadOrDeletionIsInvalid()
	{
		DataStoreRefRecord live = Ref(1, s_payloadA);
		Assert.ThrowsExactly<InvalidDataException>(() => Merge(live, Ref(1, s_payloadB)));
		Assert.ThrowsExactly<InvalidDataException>(() => Merge(live, Ref(1, default, deleted: true)));
	}

	[TestMethod]
	public void ConflictingLegacyImportsRetainResidentIncludingMetadata()
	{
		DataStoreRefRecord current = new DataStoreRefRecord { BlobHash = s_payloadA, Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.FromLegacy(false, false) };
		DataStoreRefRecord incoming = new DataStoreRefRecord { BlobHash = s_payloadB, Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.FromLegacy(false, true).Refresh(s_now) };
		Assert.AreEqual(current, Merge(current, incoming).Record);
		Assert.IsFalse(Merge(current, incoming).WriteRequired);
		DataStoreRefRecord deleted = new DataStoreRefRecord { BlobHash = default, Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.FromLegacy(true, true) };
		Assert.IsFalse(deleted.Metadata.IsFinalized);
		Assert.AreEqual(deleted, Merge(deleted, incoming).Record);
		Assert.AreEqual(current, Merge(current, deleted).Record);
	}

	[TestMethod]
	public void SameLegacyPayloadCanMergeUseAndExistingFinalization()
	{
		DataStoreRefRecord current = new DataStoreRefRecord { BlobHash = s_payloadA, Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.FromLegacy(false, false) };
		DataStoreRefRecord incoming = new DataStoreRefRecord { BlobHash = s_payloadA, Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.FromLegacy(false, true).Refresh(s_now) };
		Assert.AreEqual(incoming, Merge(current, incoming).Record);
		Assert.IsFalse(Merge(incoming, current).WriteRequired);
		Assert.IsTrue(incoming.Metadata.IsLegacy);
	}

	[TestMethod]
	public void NativeMutationDoesNotInheritLegacyFinalization()
	{
		DataStoreRefRecord legacy = new DataStoreRefRecord { BlobHash = s_payloadA, Blob = Array.Empty<byte>(), Metadata = DataStoreMergeMetadata.FromLegacy(false, true).Refresh(s_now) };
		DataStoreRefRecord native = Ref(1, s_payloadB);
		DataStoreRefRecord expected = native;
		Assert.AreEqual(expected, Merge(legacy, native).Record);
		Assert.AreEqual(expected, Merge(native, legacy).Record);
		DataStoreRefRecord deleted = Ref(1, default, deleted: true);
		Assert.AreEqual(deleted, Merge(legacy, deleted).Record);
		Assert.IsFalse(Merge(deleted, legacy).WriteRequired);
	}

	[TestMethod]
	public void LiveRefMergesAreCommutativeAndIdempotentAcrossMutationUseAndFinalization()
	{
		for (uint leftVersion = 1; leftVersion <= 3; leftVersion++)
		{
			for (uint rightVersion = 1; rightVersion <= 3; rightVersion++)
			{
				for (int flags = 0; flags < 4; flags++)
				{
					DataStoreRefRecord left = Ref(leftVersion, leftVersion == 1 ? s_payloadA : s_payloadB, 50, finalized: (flags & 1) != 0);
					DataStoreRefRecord right = Ref(rightVersion, rightVersion == 1 ? s_payloadA : s_payloadB, 100, finalized: (flags & 2) != 0);
					DataStoreRefRecord merged = Merge(left, right).Record;
					Assert.AreEqual(merged, Merge(right, left).Record);
					Assert.IsFalse(Merge(merged, left).WriteRequired);
					Assert.IsFalse(Merge(merged, right).WriteRequired);
				}
			}
		}
	}

	[TestMethod]
	public void MetadataCodecHasStableByteOrderAndReadsOnlyItsPrefix()
	{
		DataStoreMergeMetadata metadata = new DataStoreMergeMetadata(new CbObjectId(0x01020304, 0x05060708, 0x090a0b0c), 0x0102030405060708, false, true);
		byte[] destination = new byte[DataStoreMergeMetadata.SerializedLength + 1];
		destination[^1] = 0xff;
		metadata.Write(destination);
		CollectionAssert.AreEqual(new byte[] { 1, 2, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 8, 7, 6, 5, 4, 3, 2, 1, 255 }, destination);
		Assert.AreEqual(metadata, DataStoreMergeMetadata.Read(destination));
		Assert.AreEqual(metadata, DataStoreMergeMetadata.Read(destination.AsSpan(0, DataStoreMergeMetadata.SerializedLength)));
	}

	[TestMethod]
	public void RefreshedLegacyMetadataRoundTripsWithoutMintingMutation()
	{
		DataStoreMergeMetadata metadata = DataStoreMergeMetadata.FromLegacy(false, true).Refresh(s_now);
		Assert.AreEqual(metadata, RoundTrip(metadata));
		Assert.IsTrue(RoundTrip(metadata).IsLegacy);
		Assert.AreEqual(default(DataStoreMergeMetadata), RoundTrip(default));
		DataStoreMergeMetadata deletion = DataStoreMergeMetadata.CreateMutation(s_now, isDeleted: true);
		Assert.AreEqual(deletion, RoundTrip(deletion));
	}

	[TestMethod]
	public void CodecRejectsEveryTruncatedHeaderAndUnknownVersionOrFlags()
	{
		byte[] bytes = new byte[DataStoreMergeMetadata.SerializedLength];
		Ref(1, s_payloadA).Metadata.Write(bytes);
		for (int length = 0; length < bytes.Length; length++)
		{
			int truncatedLength = length;
			Assert.ThrowsExactly<InvalidDataException>(() => DataStoreMergeMetadata.Read(bytes.AsSpan(0, truncatedLength)));
			Assert.ThrowsExactly<ArgumentException>(() => default(DataStoreMergeMetadata).Write(bytes.AsSpan(0, truncatedLength)));
		}
		bytes[0] = 2;
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreMergeMetadata.Read(bytes));
		bytes[0] = 1;
		bytes[1] = 4;
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreMergeMetadata.Read(bytes));
		bytes[1] = 3;
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreMergeMetadata.Read(bytes));
	}

	[TestMethod]
	[DataRow(-1L)]
	[DataRow(0L)]
	[DataRow(long.MaxValue)]
	public void CodecRejectsInvalidNativeFreshness(long ticks)
	{
		byte[] bytes = new byte[DataStoreMergeMetadata.SerializedLength];
		Ref(1, s_payloadA).Metadata.Write(bytes);
		BinaryPrimitives.WriteInt64LittleEndian(bytes.AsSpan(14), ticks);
		Assert.ThrowsExactly<InvalidDataException>(() => DataStoreMergeMetadata.Read(bytes));
		Assert.ThrowsExactly<InvalidDataException>(() => (Ref(1, s_payloadA).Metadata with { FreshnessUtcTicks = ticks }).Write(bytes));
	}

	[TestMethod]
	public void InvalidLifecycleInputsAreRejectedBeforeMerge()
	{
		Assert.ThrowsExactly<ArgumentException>(() => DataStoreMergeMetadata.CreateMutation(DateTime.SpecifyKind(s_now, DateTimeKind.Unspecified)));
		Assert.ThrowsExactly<ArgumentException>(() => DataStoreMergeMetadata.CreateMutation(DateTime.SpecifyKind(DateTime.MinValue, DateTimeKind.Utc)));
		Assert.ThrowsExactly<ArgumentException>(() => DataStoreMergeMetadata.CreateMutation(s_now, isDeleted: true, isFinalized: true));
		Assert.ThrowsExactly<InvalidDataException>(() => Merge(null, Ref(1, s_payloadA, deleted: true)));
		Assert.ThrowsExactly<InvalidDataException>(() => Merge(null, Ref(1, default, deleted: true, finalized: true)));
	}

	private static DataStoreMergeResult<T> Merge<T>(T? resident, T incoming) where T : struct, IDataStoreTableObject<T> => T.Merge(resident, incoming);

	private static DataStoreMergeCapabilities Capabilities<T>() where T : struct, IDataStoreTableObject<T> => T.MergeCapabilities;

	private static DataStoreRefRecord Ref(uint version, IoHash hash, long freshness = 1, bool finalized = false, bool deleted = false)
		=> new DataStoreRefRecord { BlobHash = hash, Blob = Array.Empty<byte>(), Metadata = new DataStoreMergeMetadata(new CbObjectId(version, 0, 0), freshness, deleted, finalized) };

	private static DataStoreMergeMetadata RoundTrip(DataStoreMergeMetadata metadata)
	{
		byte[] bytes = new byte[DataStoreMergeMetadata.SerializedLength];
		metadata.Write(bytes);
		return DataStoreMergeMetadata.Read(bytes);
	}
}
