// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
