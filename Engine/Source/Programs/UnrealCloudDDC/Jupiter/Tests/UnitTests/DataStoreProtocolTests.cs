// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text.Json;
using EpicGames.Serialization;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class DataStoreProtocolTests
{
	private const string LegacyRef = "6437b3ac38465133ffb63b75273a8db548c5584603000000616263";
	private const string VersionedRef = "6437b3ac38465133ffb63b75273a8db548c55846fcffffff01020102030405060708090a0b0c0080ec012014d708616263";
	private const string RefTombstone = "0000000000000000000000000000000000000000ffffffff01010102030405060708090a0b0c0080ec012014d708";

	[TestMethod]
	[DataRow(false, LegacyRef)]
	[DataRow(true, LegacyRef)]
	[DataRow(false, VersionedRef)]
	[DataRow(true, VersionedRef)]
	[DataRow(false, RefTombstone)]
	[DataRow(true, RefTombstone)]
	[DataRow(false, "")]
	[DataRow(true, "")]
	[DataRow(false, "000102030405060708090a0b0c0d0e0f10111213ffffffffffffffff0100000000002000")]
	[DataRow(true, "000102030405060708090a0b0c0d0e0f10111213ffffffffffffffff0100000000002000")]
	[DataRow(false, "000102030405060708090a0b0c0d0e0f10111213d2040000")]
	[DataRow(true, "000102030405060708090a0b0c0d0e0f10111213d2040000")]
	public void PutPreservesNativeBytesAndPhysicalFinalization(bool compactBinary, string hex)
	{
		byte[] payload = Convert.FromHexString(hex);
		foreach (bool isFinalized in new[] { false, true })
		{
			DataStorePutRequest request = new DataStorePutRequest { Payload = payload, IsFinalized = isFinalized };
			DataStorePutRequest copy = RoundTrip(request, compactBinary);
			CollectionAssert.AreEqual(payload, copy.Payload.ToArray());
			Assert.AreEqual(isFinalized, copy.IsFinalized);
		}
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public void FullRecordPreservesRefMutationMetadata(bool compactBinary)
	{
		byte[] payload = Convert.FromHexString(VersionedRef);
		DataStoreRecordResponse response = new DataStoreRecordResponse
		{
			Payload = payload,
			SerializedLength = payload.Length,
			IsFinalized = false,
		};
		DataStoreRecordResponse copy = RoundTrip(response, compactBinary);
		Assert.IsTrue(copy.Payload.HasValue);
		Assert.IsNull(copy.Header);
		Assert.IsFalse(copy.IsFinalized);
		Assert.AreEqual(payload.Length, copy.SerializedLength);
		CollectionAssert.AreEqual(payload, copy.Payload.Value.ToArray());
		DataStoreRefRecord.Deserialize(copy.Payload.Value.ToArray(), out DataStoreRefRecord record);
		Assert.AreEqual(new CbObjectId(Convert.FromHexString("0102030405060708090a0b0c")), record.Metadata.MutationId);
		Assert.AreEqual(637000000000000000L, record.Metadata.FreshnessUtcTicks);
		Assert.IsTrue(record.Metadata.IsFinalized);
		CollectionAssert.AreEqual("abc"u8.ToArray(), record.Blob);
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public void HeaderProjectionRetainsFullLengthWithoutPayload(bool compactBinary)
	{
		byte[] payload = Convert.FromHexString(VersionedRef);
		DataStoreRecordResponse response = new DataStoreRecordResponse
		{
			Header = payload.AsMemory(0, 24),
			SerializedLength = payload.Length,
			IsFinalized = true,
		};
		DataStoreRecordResponse copy = RoundTrip(response, compactBinary);
		Assert.IsNull(copy.Payload);
		Assert.IsTrue(copy.Header.HasValue);
		Assert.IsTrue(copy.IsFinalized);
		Assert.AreEqual(payload.Length, copy.SerializedLength);
		CollectionAssert.AreEqual(payload[..24], copy.Header.Value.ToArray());
	}

	[TestMethod]
	[DataRow(false)]
	[DataRow(true)]
	public void OrderedMergePreservesDuplicateKeysAndResults(bool compactBinary)
	{
		const string Key = "0123456789abcdef0123456789abcdef01234567";
		DataStoreMergeRequest request = new DataStoreMergeRequest
		{
			Records =
			[
				new DataStoreMergeEntry { Key = Key, Payload = Convert.FromHexString(VersionedRef) },
				new DataStoreMergeEntry { Key = Key, Payload = Convert.FromHexString(RefTombstone) },
			],
		};
		DataStoreMergeRequest copy = RoundTrip(request, compactBinary);
		Assert.AreEqual(2, copy.Records.Length);
		for (int index = 0; index < request.Records.Length; index++)
		{
			Assert.AreEqual(Key, copy.Records[index].Key);
			CollectionAssert.AreEqual(request.Records[index].Payload.ToArray(), copy.Records[index].Payload.ToArray());
		}
		DataStoreMergeResponse response = RoundTrip(new DataStoreMergeResponse { Changed = [true, false] }, compactBinary);
		CollectionAssert.AreEqual(new[] { true, false }, response.Changed);
	}

	private static T RoundTrip<T>(T value, bool compactBinary) where T : class => compactBinary
		? CbSerializer.Deserialize<T>(CbSerializer.Serialize(value))
		: JsonSerializer.Deserialize<T>(JsonSerializer.SerializeToUtf8Bytes(value))!;
}
