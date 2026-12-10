// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGame;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Gauntlet.Tests
{
	[TestClass]
	public sealed class EpicGameTestConfigTests
	{
		[DataTestMethod]
		[DataRow(" -Auth_Type=dev_tool -Auth_Login=localhost:11442 -Auth_Password=user")]
		[DataRow(" -auth_login=127.0.0.1:11443 -AUTH_TYPE=DEV_TOOL")]
		[DataRow(" -Auth_Type=\"dev_tool\" -Auth_Login=\"localhost:11442\"")]
		[DataRow(" -Auth_Type=dev_tool -Auth_Login=[::1]:11442")]
		public void UsesLoopbackDevAuth_DevToolAgainstLoopback_ReturnsTrue(string CommandLine)
		{
			Assert.IsTrue(EpicGameTestConfig.UsesLoopbackDevAuth(CommandLine),
				"logs in with -Auth_Type=dev_tool against a DevAuthTool on this machine: " + CommandLine);
		}

		[DataTestMethod]
		[DataRow(null)]
		[DataRow("")]
		[DataRow(" -Auth_Type=dev_tool")]
		[DataRow(" -Auth_Type=dev_tool -Auth_Login=10.1.2.3:11442")]
		[DataRow(" -Auth_Type=dev_tool -Auth_Login=devauth.example.com:11442")]
		[DataRow(" -Auth_Type=exchangecode -Auth_Login=localhost:11442")]
		[DataRow(" -Auth_Type=dev_toolbox -Auth_Login=localhost:11442")]
		public void UsesLoopbackDevAuth_OtherLogins_ReturnsFalse(string? CommandLine)
		{
			Assert.IsFalse(EpicGameTestConfig.UsesLoopbackDevAuth(CommandLine!),
				"only -Auth_Type=dev_tool against a DevAuthTool on this machine counts: " + CommandLine);
		}
	}
}
