// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Serialization;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.IoStore.Tests;

[TestClass]
public class BulkDataPayloadMetaDataTests
{
	[TestMethod]
	public void DefaultConstructorIsEmpty()
	{
		BulkDataPayloadMetaData metaData = new();

		Assert.IsFalse(metaData.ChunkId.IsValid());
		Assert.AreEqual(0, metaData.Offset);
		Assert.AreEqual(0, metaData.DuplicateOffset);
		Assert.AreEqual(0, metaData.Size);
		Assert.AreEqual(BulkDataFlags.None, metaData.Flags);
		Assert.AreEqual("", metaData.OwningClass);
		Assert.AreEqual(0, metaData.Tags.Count);
	}

	[TestMethod]
	public void CbObjectConstructorReadsAllFields()
	{
		IoChunkId chunkId = IoChunkId.CreateBulkDataIoChunkId(0xAABB_CCDD_EEFF_0011ul, false, 2, IoChunkType.OptionalBulkData);

		// UsesIoDispatcher is the top bit, which checks the flags survive the round trip as an unsigned value.
		const BulkDataFlags Flags = BulkDataFlags.PayloadAtEndOfFile | BulkDataFlags.OptionalPayload | BulkDataFlags.UsesIoDispatcher;

		CbObject obj = CbObject.Build(writer =>
		{
			writer.WriteObjectId("chunkid", chunkId.AsObjectId);
			writer.WriteInteger("offset", 0x1_0000_0000L);
			writer.WriteInteger("duplicateoffset", 1024L);
			writer.WriteInteger("size", 4096L);
			writer.WriteInteger("flags", (ulong)Flags);
			writer.WriteString("owner", "Texture2D");
			writer.BeginArray("tags");
			writer.WriteStringValue("Key0");
			writer.WriteStringValue("Value0");
			writer.WriteStringValue("Key1");
			writer.WriteStringValue("Value1");
			writer.EndArray();
		});

		BulkDataPayloadMetaData metaData = new(obj);

		Assert.AreEqual(chunkId, metaData.ChunkId);
		Assert.AreEqual(0x1_0000_0000L, metaData.Offset);
		Assert.AreEqual(1024L, metaData.DuplicateOffset);
		Assert.AreEqual(4096L, metaData.Size);
		Assert.AreEqual(Flags, metaData.Flags);
		Assert.AreEqual("Texture2D", metaData.OwningClass);
		Assert.AreEqual(2, metaData.Tags.Count);
		Assert.AreEqual("Value0", metaData.Tags["Key0"]);
		Assert.AreEqual("Value1", metaData.Tags["Key1"]);
	}

	[TestMethod]
	public void CbObjectConstructorWithMissingFieldsUsesDefaults()
	{
		BulkDataPayloadMetaData metaData = new(CbObject.Build(writer => { }));

		Assert.IsFalse(metaData.ChunkId.IsValid());
		Assert.AreEqual(0, metaData.Offset);
		Assert.AreEqual(0, metaData.DuplicateOffset);
		Assert.AreEqual(0, metaData.Size);
		Assert.AreEqual(BulkDataFlags.None, metaData.Flags);
		Assert.AreEqual("", metaData.OwningClass);
		Assert.AreEqual(0, metaData.Tags.Count);
	}

	[TestMethod]
	public void EmptyTagsArrayIsEmpty()
	{
		Assert.AreEqual(0, CreateWithTags().Tags.Count);
	}

	[TestMethod]
	public void OddTagsArrayIsDiscarded()
	{
		Assert.AreEqual(0, CreateWithTags("Key0", "Value0", "Key1").Tags.Count);
	}

	[TestMethod]
	public void DuplicateTagKeyDiscardsAllTags()
	{
		Assert.AreEqual(0, CreateWithTags("Key0", "Value0", "Key1", "Value1", "Key0", "Value2").Tags.Count);
	}

	[TestMethod]
	public void IsInlineWhenPayloadNotAtEndOfFile()
	{
		Assert.IsTrue(CreateWithFlags(BulkDataFlags.None).IsInline);
		Assert.IsTrue(CreateWithFlags(BulkDataFlags.ForceInlinePayload).IsInline);
		Assert.IsFalse(CreateWithFlags(BulkDataFlags.PayloadAtEndOfFile).IsInline);
	}

	[TestMethod]
	public void IsOptionalMatchesOptionalPayloadFlag()
	{
		Assert.IsFalse(CreateWithFlags(BulkDataFlags.PayloadAtEndOfFile).IsOptional);
		Assert.IsTrue(CreateWithFlags(BulkDataFlags.PayloadAtEndOfFile | BulkDataFlags.OptionalPayload).IsOptional);
	}

	[TestMethod]
	public void IsMemoryMappedMatchesMemoryMappedPayloadFlag()
	{
		Assert.IsFalse(CreateWithFlags(BulkDataFlags.PayloadAtEndOfFile).IsMemoryMapped);
		Assert.IsTrue(CreateWithFlags(BulkDataFlags.PayloadAtEndOfFile | BulkDataFlags.MemoryMappedPayload).IsMemoryMapped);
	}

	[TestMethod]
	public void IsDuplicateNonOptionalMatchesDuplicateNonOptionalPayloadFlag()
	{
		Assert.IsFalse(CreateWithFlags(BulkDataFlags.PayloadAtEndOfFile).IsDuplicateNonOptional);
		Assert.IsTrue(CreateWithFlags(BulkDataFlags.PayloadAtEndOfFile | BulkDataFlags.DuplicateNonOptionalPayload).IsDuplicateNonOptional);
	}

	private static BulkDataPayloadMetaData CreateWithFlags(BulkDataFlags flags)
	{
		return new BulkDataPayloadMetaData(CbObject.Build(writer => writer.WriteInteger("flags", (ulong)flags)));
	}

	private static BulkDataPayloadMetaData CreateWithTags(params string[] tagEntries)
	{
		CbObject obj = CbObject.Build(writer =>
		{
			writer.BeginArray("tags");
			foreach (string tagEntry in tagEntries)
			{
				writer.WriteStringValue(tagEntry);
			}
			writer.EndArray();
		});

		return new BulkDataPayloadMetaData(obj);
	}
}
