// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using System.Text.Json;
using EpicGames.Serialization;
using Jupiter.Common;
using Jupiter.DataStore;
using Jupiter.Implementation;
using Jupiter.Implementation.Blob;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Jupiter.Tests.Unit;

[TestClass]
public class HexFormattingTests
{
	private const string UpperIdentifier = "000AAF123456789ABCDE0123456789ABCDEF0FF1";
	private const string LowerIdentifier = "000aaf123456789abcde0123456789abcdef0ff1";

	private static byte[] IdentifierBytes() => new byte[]
	{
		0x00, 0x0a, 0xaf, 0x12, 0x34, 0x56, 0x78, 0x9a,
		0xbc, 0xde, 0x01, 0x23, 0x45, 0x67, 0x89, 0xab,
		0xcd, 0xef, 0x0f, 0xf1
	};

	[TestMethod]
	[DataRow(new byte[0], "", "")]
	[DataRow(new byte[] { 0x00 }, "00", "00")]
	[DataRow(new byte[] { 0x0a }, "0A", "0a")]
	[DataRow(new byte[] { 0xaf, 0xff }, "AFFF", "afff")]
	[DataRow(new byte[] { 0x00, 0x01, 0x0a, 0xaf, 0xff }, "00010AAFFF", "00010aafff")]
	public void FormatsExactHexWithoutChangingInput(byte[] bytes, string upper, string lower)
	{
		byte[] original = (byte[])bytes.Clone();
		Assert.AreEqual(upper, StringUtils.FormatAsHexString(bytes));
		Assert.AreEqual(lower, StringUtils.FormatAsHexLowerString(bytes));
		CollectionAssert.AreEqual(original, bytes);
	}

	[TestMethod]
	public void FormatsEveryByteValue()
	{
		const string Upper =
			"000102030405060708090A0B0C0D0E0F101112131415161718191A1B1C1D1E1F" +
			"202122232425262728292A2B2C2D2E2F303132333435363738393A3B3C3D3E3F" +
			"404142434445464748494A4B4C4D4E4F505152535455565758595A5B5C5D5E5F" +
			"606162636465666768696A6B6C6D6E6F707172737475767778797A7B7C7D7E7F" +
			"808182838485868788898A8B8C8D8E8F909192939495969798999A9B9C9D9E9F" +
			"A0A1A2A3A4A5A6A7A8A9AAABACADAEAFB0B1B2B3B4B5B6B7B8B9BABBBCBDBEBF" +
			"C0C1C2C3C4C5C6C7C8C9CACBCCCDCECFD0D1D2D3D4D5D6D7D8D9DADBDCDDDEDF" +
			"E0E1E2E3E4E5E6E7E8E9EAEBECEDEEEFF0F1F2F3F4F5F6F7F8F9FAFBFCFDFEFF";
		const string Lower =
			"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f" +
			"202122232425262728292a2b2c2d2e2f303132333435363738393a3b3c3d3e3f" +
			"404142434445464748494a4b4c4d4e4f505152535455565758595a5b5c5d5e5f" +
			"606162636465666768696a6b6c6d6e6f707172737475767778797a7b7c7d7e7f" +
			"808182838485868788898a8b8c8d8e8f909192939495969798999a9b9c9d9e9f" +
			"a0a1a2a3a4a5a6a7a8a9aaabacadaeafb0b1b2b3b4b5b6b7b8b9babbbcbdbebf" +
			"c0c1c2c3c4c5c6c7c8c9cacbcccdcecfd0d1d2d3d4d5d6d7d8d9dadbdcdddedf" +
			"e0e1e2e3e4e5e6e7e8e9eaebecedeeeff0f1f2f3f4f5f6f7f8f9fafbfcfdfeff";
		byte[] bytes = new byte[256];
		for (int i = 0; i < bytes.Length; i++)
		{
			bytes[i] = (byte)i;
		}
		FormatsExactHexWithoutChangingInput(bytes, Upper, Lower);
	}

	[TestMethod]
	public void LowercaseFormatterHonorsSpanBoundaries()
	{
		byte[] bytes = { 0x12, 0x00, 0x0a, 0xaf, 0xff, 0x34 };
		byte[] original = (byte[])bytes.Clone();
		Assert.AreEqual("000aafff", StringUtils.FormatAsHexLowerString(bytes.AsSpan(1, 4)));
		Assert.AreEqual("", StringUtils.FormatAsHexLowerString(bytes.AsSpan(2, 0)));
		Assert.AreEqual("", StringUtils.FormatAsHexLowerString(default));
		CollectionAssert.AreEqual(original, bytes);
	}

	[TestMethod]
	public void UppercaseFormatterRejectsNull()
	{
		Assert.ThrowsExactly<ArgumentNullException>(() => StringUtils.FormatAsHexString(null!));
	}

	[TestMethod]
	public void IdentifiersPreserveCasingAndBlobStringCache()
	{
		byte[] bytes = IdentifierBytes();
		Assert.AreEqual(UpperIdentifier, new ContentHash(bytes).ToString());
		Assert.AreEqual(UpperIdentifier, new ContentId(bytes).ToString());
		Assert.AreEqual(LowerIdentifier, new RefId(bytes).ToString());
		BlobId blob = new BlobId(bytes);
		string first = blob.ToString();
		Assert.AreEqual(UpperIdentifier, first);
		Assert.AreSame(first, blob.ToString());
		Assert.IsTrue(BlobId.TryParse(LowerIdentifier, out BlobId? parsed));
		Assert.AreEqual(UpperIdentifier, parsed!.ToString());
		CollectionAssert.AreEqual(bytes, parsed.HashData);
	}

	[TestMethod]
	public void PartitionKeyPreservesByteOrderAndLeadingZeros()
	{
		byte[] bytes = IdentifierBytes();
		DataStorePartitionKey key = new DataStorePartitionKey(bytes);
		Assert.AreEqual(UpperIdentifier, key.ToString());
		Span<byte> copied = stackalloc byte[DataStorePartitionKey.Length];
		key.CopyTo(copied);
		CollectionAssert.AreEqual(bytes, copied.ToArray());
		CollectionAssert.AreEqual(bytes, key.ToByteArray());
		Assert.AreEqual(key, new DataStorePartitionKey(StringUtils.ToHashFromHexString(key.ToString())));
		Assert.AreEqual(key, new DataStorePartitionKey(StringUtils.ToHashFromHexString(LowerIdentifier)));
		CollectionAssert.AreEqual(IdentifierBytes(), bytes);
	}

	[TestMethod]
	public void DefaultPartitionKeyFormatsAsFortyZeros()
	{
		DataStorePartitionKey key = default;
		Assert.AreEqual("0000000000000000000000000000000000000000", key.ToString());
		Span<byte> copied = stackalloc byte[DataStorePartitionKey.Length];
		copied.Fill(0xff);
		key.CopyTo(copied);
		CollectionAssert.AreEqual(new byte[20], copied.ToArray());
		CollectionAssert.AreEqual(new byte[20], key.ToByteArray());
		Assert.AreEqual(key, new DataStorePartitionKey(StringUtils.ToHashFromHexString(key.ToString())));
	}

	[TestMethod]
	public void JsonIdentifiersPreserveExactTextAndRoundTrip()
	{
		byte[] bytes = IdentifierBytes();
		string contentJson = JsonSerializer.Serialize(new ContentHash(bytes));
		string blobJson = JsonSerializer.Serialize(new BlobId(bytes));
		string refJson = JsonSerializer.Serialize(new RefId(bytes));
		Assert.AreEqual('"' + UpperIdentifier + '"', contentJson);
		Assert.AreEqual('"' + UpperIdentifier + '"', blobJson);
		Assert.AreEqual('"' + LowerIdentifier + '"', refJson);
		CollectionAssert.AreEqual(bytes, JsonSerializer.Deserialize<ContentHash>(contentJson)!.HashData);
		CollectionAssert.AreEqual(bytes, JsonSerializer.Deserialize<BlobId>(blobJson)!.HashData);
		Assert.AreEqual(new RefId(bytes), JsonSerializer.Deserialize<RefId>(refJson));
	}

	[TestMethod]
	public void CompactBinaryIdentifiersPreserveBytesAndReferenceCasing()
	{
		byte[] bytes = IdentifierBytes();
		byte[] content = CbSerializer.SerializeToByteArray(new ContentHash(bytes));
		byte[] blob = CbSerializer.SerializeToByteArray(new BlobId(bytes));
		byte[] reference = CbSerializer.SerializeToByteArray(new RefId(bytes));
		CollectionAssert.AreEqual(bytes, new CbField(content).AsHash().ToByteArray());
		CollectionAssert.AreEqual(bytes, new CbField(blob).AsHash().ToByteArray());
		Assert.AreEqual(LowerIdentifier, new CbField(reference).AsString());
		Assert.AreEqual(UpperIdentifier, CbSerializer.Deserialize<ContentHash>(content).ToString());
		Assert.AreEqual(UpperIdentifier, CbSerializer.Deserialize<BlobId>(blob).ToString());
		Assert.AreEqual(LowerIdentifier, CbSerializer.Deserialize<RefId>(reference).ToString());
	}

	[TestMethod]
	public void StorageKeysPreserveTextAndBinaryIdentifiers()
	{
		byte[] bytes = IdentifierBytes();
		BlobId blob = new BlobId(bytes);
		Assert.AreEqual("000A/" + UpperIdentifier, blob.AsS3Key());
		ScyllaBlobIdentifier stored = new ScyllaBlobIdentifier(blob);
		CollectionAssert.AreEqual(bytes, stored.Hash);
		Assert.AreEqual(UpperIdentifier, stored.AsBlobIdentifier().ToString());
		ScyllaBucketReferencedBlob referenced = new ScyllaBucketReferencedBlob("test", new BucketId("bucket"), blob);
		Assert.AreEqual("000a", referenced.HashPrefix);
		CollectionAssert.AreEqual(bytes, referenced.BlobId);
	}

	[TestMethod]
	public void Sha1TextRemainsUppercase()
	{
		Assert.AreEqual("A9993E364706816ABA3E25717850C26C9CD0D89D", Sha1Utils.GetSHA1AsString(Encoding.ASCII.GetBytes("abc")));
	}
}
