// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Net;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Gauntlet.Tests.Framework
{
	[TestClass]
	public sealed class TestExecutorReadyCheckTests
	{
		[TestMethod]
		public void GetReadyCheckEventId_OtherException_IsReported()
		{
			Exception Ex = new InvalidOperationException("Project setup failed");

			Assert.AreEqual(KnownLogEvents.Gauntlet.Id, TestExecutor.GetReadyCheckEventId(Ex).Id);
		}

		[TestMethod]
		public void GetReadyCheckEventId_WrappedWebException_IsIgnored()
		{
			Exception Ex = new Exception("Device reservation unsuccessful", new WebException("Timed out"));

			Assert.AreEqual(KnownLogEvents.Horde_BuildHealth_Ignore.Id, TestExecutor.GetReadyCheckEventId(Ex).Id);
		}

		[TestMethod]
		public void GetReadyCheckEventId_DeviceException_IsIgnored()
		{
			Exception Ex = new DeviceException("No devices available");

			Assert.AreEqual(KnownLogEvents.Horde_BuildHealth_Ignore.Id, TestExecutor.GetReadyCheckEventId(Ex).Id);
		}
	}
}
