// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.IoStore.Tests;

[TestClass]
public class PackageIdTests
{
	[TestMethod]
	public void DefaultIsInvalid()
	{
		Assert.IsFalse(new PackageId().IsValid);
	}

	[TestMethod]
	public void NonZeroIsValid()
	{
		Assert.IsTrue(new PackageId(0x1ul).IsValid);
	}

	[TestMethod]
	public void EqualValuesAreEqual()
	{
		Assert.AreEqual(new PackageId(42), new PackageId(42));
	}

	[TestMethod]
	public void DifferentValuesAreNotEqual()
	{
		Assert.AreNotEqual(new PackageId(42), new PackageId(43));
	}
}
