// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.IoStore.Tests;

[TestClass]
public class BulkDataCookedIndexTests
{
	[TestMethod]
	public void DefaultIsNotSet()
	{
		Assert.IsFalse(new BulkDataCookedIndex().IsSet);
	}

	[TestMethod]
	public void NonZeroIsSet()
	{
		Assert.IsTrue(new BulkDataCookedIndex(1).IsSet);
	}

	[TestMethod]
	public void NoneIsDefaultAndNotSet()
	{
		Assert.AreEqual(default, BulkDataCookedIndex.None);
		Assert.IsFalse(BulkDataCookedIndex.None.IsSet);
	}

	[TestMethod]
	public void ExtensionOfUnsetIsEmpty()
	{
		Assert.AreEqual("", BulkDataCookedIndex.None.Extension);
	}

	[TestMethod]
	[DataRow((byte)1, "001")]
	[DataRow((byte)42, "042")]
	[DataRow((byte)255, "255")]
	public void ExtensionIsThreeDigits(byte value, string expected)
	{
		Assert.AreEqual(expected, new BulkDataCookedIndex(value).Extension);
	}
}
