// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace Gauntlet.Tests
{
	[TestClass]
	public sealed class GauntletCommandLineTests
	{
		[DataTestMethod]
		[DataRow("-unattended -LogCmds=\"LogNet Warning\"", "LogNet Warning,LogInit Verbose,LogSockets Verbose")]
		[DataRow("-unattended", "LogInit Verbose,LogSockets Verbose")]
		public void AddOrAppendParamValue_LogCmds_FollowsWhatTheLineAlreadyCarries(string RawCommandLine, string ExpectedLogCmds)
		{
			GauntletCommandLine CommandLine = new GauntletCommandLine();
			CommandLine.AddRawCommandline(RawCommandLine);

			CommandLine.AddOrAppendParamValue("LogCmds", "LogInit Verbose,LogSockets Verbose");

			StringAssert.Contains(CommandLine.GenerateFullCommandLine(), string.Format("-LogCmds=\"{0}\"", ExpectedLogCmds));
		}
	}
}
