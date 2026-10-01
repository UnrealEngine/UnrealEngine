// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.IoStore.Tests;

[TestClass]
public class IoChunkTypeTests
{
	[TestMethod]
	public void IsBulkDataTypeOnlyForBulkDataTypes()
	{
		for (byte value = 0; value <= (byte)IoChunkType.MAX; value++)
		{
			IoChunkType chunkType = (IoChunkType)value;
			bool expected = chunkType == IoChunkType.BulkData
				|| chunkType == IoChunkType.OptionalBulkData
				|| chunkType == IoChunkType.MemoryMappedBulkData;

			Assert.AreEqual(expected, chunkType.IsBulkDataType(), chunkType.ToString());
		}
	}
}
