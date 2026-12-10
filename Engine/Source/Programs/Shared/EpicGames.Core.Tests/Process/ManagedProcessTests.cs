// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Runtime.Versioning;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Core.Tests;

[TestClass]
[SupportedOSPlatform("windows")]
public class ManagedProcessTests
{
	[ClassInitialize]
	public static void ClassInit(TestContext _)
	{
		if (!OperatingSystem.IsWindows())
		{
			Assert.Inconclusive("ManagedProcess tests only run on Windows");
		}
	}

	[TestMethod]
	public void EnvironmentPassesNonAsciiValues()
	{
		const string Value = "Zoë-Ł-日本";

		Dictionary<string, string> environment = ManagedProcess.GetCurrentEnvVars();
		environment["UE_ENV_TEST"] = Value;

		string cmdExe = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "cmd.exe");
		using ManagedProcess process = new(null, cmdExe, $"/d /c if \"%UE_ENV_TEST%\"==\"{Value}\" (exit 0) else (exit 1)", null, environment, ProcessPriorityClass.Normal);
		process.ReadAllLines();
		process.WaitForExit();

		Assert.AreEqual(0, process.ExitCode);
	}
}
