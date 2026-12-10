// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.UBA.Tests;

[TestClass]
public sealed class UbaHostNativeLibraryTests
{
	[TestMethod]
	public void LoadsUbaHostFromRuntimesFolder()
	{
		Assert.IsTrue(Utils.IsAvailable(), "UbaHost isn't in the runtimes folder beside EpicGames.UBA");

		using ILogger logger = ILogger.CreateNullLogger();

		Assert.AreNotEqual(IntPtr.Zero, logger.GetHandle());
	}
}
