// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using JobDriver.Execution;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace JobDriver.Tests.Execution
{
	[TestClass]
	public class PathPrefixTest
	{
		static string Join(params string[] entries) => String.Join(Path.PathSeparator, entries);

		static Dictionary<string, string> Env(params (string Key, string Value)[] entries)
		{
			Dictionary<string, string> environment = new Dictionary<string, string>(StringComparer.Ordinal);
			foreach ((string key, string value) in entries)
			{
				environment[key] = value;
			}
			return environment;
		}

		[TestMethod]
		public void AddToPath_PrefixKeepsExistingPath()
		{
			Dictionary<string, string> environment = Env(("PATH", Join("a", "b")));
			JobExecutor.AddToPath(environment, ["dir"], []);
			Assert.AreEqual(Join("dir", "a", "b"), environment["PATH"]);
		}

		[TestMethod]
		public void AddToPath_SuffixGoesLastAndOnlyWhenMissing()
		{
			Dictionary<string, string> environment = Env(("PATH", Join("a", "b")));
			JobExecutor.AddToPath(environment, [], ["c"]);
			Assert.AreEqual(Join("a", "b", "c"), environment["PATH"]);

			JobExecutor.AddToPath(environment, [], ["a"]);
			Assert.AreEqual(Join("a", "b", "c"), environment["PATH"]);
		}

		[TestMethod]
		public void AddToPath_MatchesKeyCaseOnlyOnWindows()
		{
			Dictionary<string, string> environment = Env(("Path", "a"));
			JobExecutor.AddToPath(environment, ["dir"], []);
			if (OperatingSystem.IsWindows())
			{
				Assert.AreEqual(1, environment.Count);
				Assert.AreEqual(Join("dir", "a"), environment["Path"]);
			}
			else
			{
				Assert.AreEqual("a", environment["Path"]);
				Assert.AreEqual("dir", environment["PATH"]);
			}
		}

		[TestMethod]
		public void AddToPath_DuplicateSpellings()
		{
			Dictionary<string, string> environment = Env(("Path", "x"), ("PATH", "a"));
			JobExecutor.AddToPath(environment, ["dir"], []);
			Assert.AreEqual(Join("dir", "a"), environment["PATH"]);
			Assert.AreEqual(OperatingSystem.IsWindows() ? Join("dir", "x") : "x", environment["Path"]);
		}

		[TestMethod]
		public void AddToPath_CreatesPathWhenMissing()
		{
			Dictionary<string, string> environment = Env();
			JobExecutor.AddToPath(environment, ["dir"], []);
			Assert.AreEqual("dir", environment["PATH"]);
		}

		[TestMethod]
		public void AddToPath_NoDirectoriesLeavesEnvironmentAlone()
		{
			Dictionary<string, string> environment = Env();
			JobExecutor.AddToPath(environment, [], []);
			Assert.AreEqual(0, environment.Count);
		}
	}
}
