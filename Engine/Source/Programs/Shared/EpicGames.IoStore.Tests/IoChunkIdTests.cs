// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Buffers.Binary;
using System.Collections.Generic;
using EpicGames.Serialization;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.IoStore.Tests;

[TestClass]
public class IoChunkIdTests
{
	[TestMethod]
	public void DefaultConstructorIsInvalid()
	{
		IoChunkId chunkId = new();
		Assert.IsFalse(chunkId.IsValid());
	}

	[TestMethod]
	public void CreatePackageDataChunkIdIsValid()
	{
		IoChunkId chunkId = IoChunkId.CreatePackageDataChunkId(new PackageId(0x0123_4567_89AB_CDEFul));
		Assert.IsTrue(chunkId.IsValid());
	}

	[TestMethod]
	public void CreatePackageDataChunkIdRoundTripsPackageId()
	{
		PackageId packageId = new(0x0123_4567_89AB_CDEFul);
		IoChunkId chunkId = IoChunkId.CreatePackageDataChunkId(packageId);
		Assert.AreEqual(packageId, chunkId.AsPackage.PackageId);
	}

	[TestMethod]
	public void CreateBulkDataIoChunkIdRoundTripsFields()
	{
		const ulong PackageIdValue = 0xFEED_FACE_DEAD_BEEFul;
		const byte ChunkGroup = 7;
		const IoChunkType ChunkType = IoChunkType.OptionalBulkData;

		IoChunkId chunkId = IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, ChunkGroup, ChunkType);

		Assert.IsTrue(chunkId.IsValid());

		BulkDataIoChunkId bulkData = chunkId.AsBulkData;
		Assert.AreEqual(new PackageId(PackageIdValue), bulkData.PackageId);
		Assert.AreEqual(ChunkGroup, bulkData.BulkDataCookedIndex.Value);
		Assert.AreEqual(ChunkType, bulkData.IoChunkType);
		Assert.IsFalse(bulkData.MultiOutputIndexEnabled);
	}

	[TestMethod]
	public void CreateBulkDataIoChunkIdMultiOutputIndexEnabled()
	{
		IoChunkId chunkId = IoChunkId.CreateBulkDataIoChunkId(0x1ul, true, 0, IoChunkType.BulkData);
		Assert.IsTrue(chunkId.AsBulkData.MultiOutputIndexEnabled);
	}

	[TestMethod]
	public void CreateBulkDataIoChunkIdMultiOutputIndexDisabled()
	{
		IoChunkId chunkId = IoChunkId.CreateBulkDataIoChunkId(0x1ul, false, 0, IoChunkType.BulkData);
		Assert.IsFalse(chunkId.AsBulkData.MultiOutputIndexEnabled);
	}

	[TestMethod]
	public void InvalidChunkTypeByteCollapsesToInvalid()
	{
		// Type byte greater than IoChunkType.MAX should be reported as Invalid by the accessor.
		byte[] data = new byte[12];
		BinaryPrimitives.WriteUInt64LittleEndian(data, 0x1ul);
		data[11] = 0xFF;

		CbObjectId objectId = new(data);
		CbObject obj = CbObject.Build(writer => writer.WriteObjectId("id", objectId));
		IoChunkId chunkId = new(obj["id"]);

		Assert.IsTrue(chunkId.IsValid());
		Assert.AreEqual(IoChunkType.Invalid, chunkId.AsBulkData.IoChunkType);
	}

	[TestMethod]
	public void CbFieldRoundTrip()
	{
		IoChunkId original = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, true, 3, IoChunkType.MemoryMappedBulkData);
		CbObject obj = CbObject.Build(writer => writer.WriteObjectId("id", original.AsObjectId));

		Assert.AreEqual(original, new IoChunkId(obj["id"]));
	}

	[TestMethod]
	public void CbFieldFromAllZeroObjectIdIsInvalid()
	{
		CbObject obj = CbObject.Build(writer => writer.WriteObjectId("id", CbObjectId.Zero));
		IoChunkId chunkId = new(obj["id"]);
		Assert.IsFalse(chunkId.IsValid());
	}

	[TestMethod]
	public void ToStringOfDefaultReturnsAllZeros()
	{
		Assert.AreEqual("000000000000000000000000", new IoChunkId().ToString());
	}

	[TestMethod]
	public void ToStringIsUpperCaseAnd24Chars()
	{
		IoChunkId chunkId = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, true, 3, IoChunkType.MemoryMappedBulkData);
		string hex = chunkId.ToString();
		Assert.AreEqual(24, hex.Length);
		Assert.AreEqual(hex.ToUpperInvariant(), hex);
	}

	[TestMethod]
	public void ToStringEncodesExpectedBytes()
	{
		IoChunkId chunkId = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, true, 3, IoChunkType.MemoryMappedBulkData);
		Assert.AreEqual("1100FFEEDDCCBBAA00010304", chunkId.ToString());
	}

	[TestMethod]
	public void FromStringRoundTripsThroughToString()
	{
		IoChunkId original = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, true, 3, IoChunkType.MemoryMappedBulkData);
		Assert.AreEqual(original, IoChunkId.FromString(original.ToString()));
	}

	[TestMethod]
	public void FromStringAcceptsUpperCaseHex()
	{
		IoChunkId chunkId = IoChunkId.FromString("1100FFEEDDCCBBAA00010304");
		Assert.IsTrue(chunkId.IsValid());
		Assert.AreEqual(new PackageId(0xAABB_CCDD_EEFF_0011ul), chunkId.AsBulkData.PackageId);
	}

	[TestMethod]
	public void FromStringWithWrongLengthReturnsInvalid()
	{
		Assert.IsFalse(IoChunkId.FromString("abc").IsValid());
		Assert.IsFalse(IoChunkId.FromString(new string('0', 23)).IsValid());
		Assert.IsFalse(IoChunkId.FromString(new string('0', 25)).IsValid());
	}

	[TestMethod]
	public void FromStringWithNonHexReturnsInvalid()
	{
		Assert.IsFalse(IoChunkId.FromString("zzzzzzzzzzzzzzzzzzzzzzzz").IsValid());
	}

	[TestMethod]
	public void FromStringWithNullReturnsInvalid()
	{
		Assert.IsFalse(IoChunkId.FromString(null!).IsValid());
	}

	[TestMethod]
	public void FromStringWithAllZerosIsInvalid()
	{
		Assert.IsFalse(IoChunkId.FromString("000000000000000000000000").IsValid());
	}

	[TestMethod]
	public void ChunkTypeAtMaxIsDecoded()
	{
		IoChunkId chunkId = IoChunkId.FromString("01000000000000000000000E");
		Assert.AreEqual(IoChunkType.PrecompiledShaderCache, chunkId.AsBulkData.IoChunkType);
	}

	[TestMethod]
	public void ChunkTypeAboveMaxIsInvalid()
	{
		IoChunkId chunkId = IoChunkId.FromString("01000000000000000000000F");
		Assert.IsTrue(chunkId.IsValid());
		Assert.AreEqual(IoChunkType.Invalid, chunkId.AsBulkData.IoChunkType);
	}

	[TestMethod]
	public void AsObjectIdOfDefaultIsZero()
	{
		Assert.AreEqual(CbObjectId.Zero, new IoChunkId().AsObjectId);
	}

	[TestMethod]
	public void AsObjectIdRoundTrips()
	{
		IoChunkId original = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, true, 3, IoChunkType.MemoryMappedBulkData);
		Assert.AreEqual(original, new IoChunkId(original.AsObjectId));
	}

	[TestMethod]
	public void MultiOutputIndexEnabledIsFalseForDefault()
	{
		Assert.IsFalse(new IoChunkId().MultiOutputIndexEnabled);
	}

	[TestMethod]
	public void MultiOutputIndexEnabledIsFalseForPackageData()
	{
		IoChunkId chunkId = IoChunkId.CreatePackageDataChunkId(new PackageId(0x0123_4567_89AB_CDEFul));
		Assert.IsFalse(chunkId.MultiOutputIndexEnabled);
	}

	[TestMethod]
	public void CreatePackageDataChunkIdUsesExportBundleDataType()
	{
		IoChunkId chunkId = IoChunkId.CreatePackageDataChunkId(new PackageId(0x0123_4567_89AB_CDEFul));
		Assert.AreEqual(IoChunkType.ExportBundleData, chunkId.AsBulkData.IoChunkType);
	}

	[TestMethod]
	public void CreatePackageDataChunkIdWithInvalidPackageIdIsValid()
	{
		// The chunk type byte is always non-zero, so the chunk ID is valid even though the package ID is not.
		IoChunkId chunkId = IoChunkId.CreatePackageDataChunkId(new PackageId());
		Assert.IsTrue(chunkId.IsValid());
		Assert.IsFalse(chunkId.AsPackage.PackageId.IsValid);
	}

	[TestMethod]
	public void CreateBulkDataIoChunkIdDoesNotValidateChunkType()
	{
		IoChunkId chunkId = IoChunkId.CreateBulkDataIoChunkId(0x1ul, false, 0, IoChunkType.ExportBundleData);
		Assert.AreEqual(IoChunkType.ExportBundleData, chunkId.AsBulkData.IoChunkType);
	}

	[TestMethod]
	public void DefaultDecodesToEmptyComponents()
	{
		IoChunkId chunkId = new();
		BulkDataIoChunkId bulkData = chunkId.AsBulkData;

		Assert.IsFalse(bulkData.PackageId.IsValid);
		Assert.AreEqual(BulkDataCookedIndex.None, bulkData.BulkDataCookedIndex);
		Assert.AreEqual(IoChunkType.Invalid, bulkData.IoChunkType);
		Assert.IsFalse(bulkData.MultiOutputIndexEnabled);
		Assert.IsFalse(chunkId.AsPackage.PackageId.IsValid);
	}

	[TestMethod]
	public void SameBytesAreEqual()
	{
		IoChunkId first = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, true, 3, IoChunkType.MemoryMappedBulkData);
		IoChunkId second = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, true, 3, IoChunkType.MemoryMappedBulkData);

		Assert.AreNotSame(first, second);
		Assert.AreEqual(first, second);
		Assert.IsTrue(first == second);
		Assert.IsFalse(first != second);
		Assert.IsTrue(first.Equals((object)second));
		Assert.AreEqual(first.GetHashCode(), second.GetHashCode());
	}

	[TestMethod]
	public void DifferentBytesAreNotEqual()
	{
		IoChunkId baseline = IoChunkId.CreateBulkDataIoChunkId(0x1ul, false, 0, IoChunkType.BulkData);
		IoChunkId[] variants =
		[
			IoChunkId.CreateBulkDataIoChunkId(0x2ul, false, 0, IoChunkType.BulkData),
			IoChunkId.CreateBulkDataIoChunkId(0x1ul, true, 0, IoChunkType.BulkData),
			IoChunkId.CreateBulkDataIoChunkId(0x1ul, false, 1, IoChunkType.BulkData),
			IoChunkId.CreateBulkDataIoChunkId(0x1ul, false, 0, IoChunkType.OptionalBulkData),
		];

		foreach (IoChunkId variant in variants)
		{
			Assert.AreNotEqual(baseline, variant, variant.ToString());
			Assert.IsTrue(baseline != variant, variant.ToString());
		}
	}

	[TestMethod]
	public void InvalidIdsAreEqual()
	{
		IoChunkId defaultId = new();

		Assert.AreEqual(defaultId, IoChunkId.FromString("000000000000000000000000"));
		Assert.AreEqual(defaultId, IoChunkId.FromString("abc"));
		Assert.AreEqual(defaultId, new IoChunkId(CbObjectId.Zero));
		Assert.AreEqual(defaultId.GetHashCode(), IoChunkId.FromString("000000000000000000000000").GetHashCode());
	}

	[TestMethod]
	public void NullAndOtherTypesAreNotEqual()
	{
		IoChunkId chunkId = IoChunkId.CreateBulkDataIoChunkId(0x1ul, false, 0, IoChunkType.BulkData);
		IoChunkId? nullId = GetNullChunkId();
		IoChunkId? otherNullId = GetNullChunkId();

		Assert.IsFalse(chunkId.Equals(nullId));
		Assert.IsFalse(chunkId.Equals((object?)nullId));
		Assert.IsFalse(chunkId == nullId);
		Assert.IsFalse(nullId == chunkId);
		Assert.IsTrue(nullId == otherNullId);
		Assert.IsFalse(chunkId.Equals((object)chunkId.ToString()));
	}

	[TestMethod]
	public void EqualIdsShareHashSetEntry()
	{
		IoChunkId first = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, true, 3, IoChunkType.MemoryMappedBulkData);
		IoChunkId second = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, true, 3, IoChunkType.MemoryMappedBulkData);

		HashSet<IoChunkId> chunkIds = [first];
		Assert.IsFalse(chunkIds.Add(second));
		Assert.IsTrue(chunkIds.Contains(second));
	}

	[TestMethod]
	public void EqualIdsShareDictionaryEntry()
	{
		const ulong PackageIdValue = 0xAABB_CCDD_EEFF_0011ul;

		Dictionary<IoChunkId, string> payloads = new()
		{
			[IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 0, IoChunkType.BulkData)] = "Original",
		};

		IoChunkId lookupId = IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 0, IoChunkType.BulkData);
		Assert.IsTrue(payloads.TryGetValue(lookupId, out string? payload));
		Assert.AreEqual("Original", payload);

		payloads[IoChunkId.FromString(lookupId.ToString())] = "Replaced";
		Assert.AreEqual(1, payloads.Count);
		Assert.AreEqual("Replaced", payloads[lookupId]);

		Assert.IsTrue(payloads.Remove(IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 0, IoChunkType.BulkData)));
		Assert.AreEqual(0, payloads.Count);
	}

	[TestMethod]
	public void ChunksOfOnePackageAreDistinctKeys()
	{
		const ulong PackageIdValue = 0xAABB_CCDD_EEFF_0011ul;

		IoChunkId[] chunkIds =
		[
			IoChunkId.CreatePackageDataChunkId(new PackageId(PackageIdValue)),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 0, IoChunkType.BulkData),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 0, IoChunkType.OptionalBulkData),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 0, IoChunkType.MemoryMappedBulkData),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 1, IoChunkType.BulkData),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, true, 0, IoChunkType.BulkData),
		];

		Dictionary<IoChunkId, int> indices = [];
		for (int index = 0; index < chunkIds.Length; index++)
		{
			indices.Add(chunkIds[index], index);
		}

		for (int index = 0; index < chunkIds.Length; index++)
		{
			Assert.AreEqual(index, indices[chunkIds[index]], chunkIds[index].ToString());
		}
	}

	[TestMethod]
	public void ChunksOfOnePackageHaveDifferentHashCodes()
	{
		const ulong PackageIdValue = 0xAABB_CCDD_EEFF_0011ul;

		// Guards against hashing only the package ID bytes, which puts every chunk of a package in one bucket.
		int[] hashCodes =
		[
			IoChunkId.CreatePackageDataChunkId(new PackageId(PackageIdValue)).GetHashCode(),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 0, IoChunkType.BulkData).GetHashCode(),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 0, IoChunkType.OptionalBulkData).GetHashCode(),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 0, IoChunkType.MemoryMappedBulkData).GetHashCode(),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, false, 1, IoChunkType.BulkData).GetHashCode(),
			IoChunkId.CreateBulkDataIoChunkId(PackageIdValue, true, 0, IoChunkType.BulkData).GetHashCode(),
		];

		Assert.AreEqual(hashCodes.Length, new HashSet<int>(hashCodes).Count);
	}

	[TestMethod]
	public void HighBitPackageIdRoundTrips()
	{
		PackageId packageId = new(0x8000_0000_0000_0001ul);
		IoChunkId chunkId = IoChunkId.CreatePackageDataChunkId(packageId);
		Assert.AreEqual(packageId, chunkId.AsPackage.PackageId);
	}

	/// <summary>
	/// Returns null through a call so the analyzers cannot treat the null comparisons as constant.
	/// </summary>
	private static IoChunkId? GetNullChunkId()
	{
		return null;
	}
}
