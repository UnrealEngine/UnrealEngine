// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;
using UE;

namespace Gauntlet.Tests
{
	[TestClass]
	public sealed class AutomationTestConfigTests
	{
		[DataTestMethod]
		[DataRow(null)]
		[DataRow("")]
		[DataRow(" , ")]
		public void GetVerboseLogCmdsValue_NothingRequested_IsEmpty(string? RequestedCategories)
		{
			Assert.AreEqual(string.Empty, AutomationTestConfig.GetVerboseLogCmdsValue(RequestedCategories!));
		}

		[DataTestMethod]
		[DataRow("LogNet,LogInit")]
		[DataRow(" LogNet , ,LogInit,")]
		[DataRow("LogNet,LogInit,LogNet")]
		public void GetVerboseLogCmdsValue_Option_KeepsTheOptionOrderOnceEach(string RequestedCategories)
		{
			Assert.AreEqual("LogNet Verbose,LogInit Verbose", AutomationTestConfig.GetVerboseLogCmdsValue(RequestedCategories));
		}
	}
}
