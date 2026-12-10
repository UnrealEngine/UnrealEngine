// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

[TestClass]
public class ConfigValueTrackerTests
{
	/// <summary>
	/// Receives the keys of section S that ConfigCache.ReadSettings reads
	/// </summary>
	private sealed class ReadSettingsTarget
	{
		/// <summary>
		/// Key K of section S
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "S", "K")]
		public string? K { get; set; }

		/// <summary>
		/// Key C of section S
		/// </summary>
		[ConfigFile(ConfigHierarchyType.Engine, "S", "C")]
		public string? C { get; set; }
	}

	/// <summary>
	/// Writes DefaultEngine.ini in a config directory and drops the cached config
	/// </summary>
	/// <param name="configDirectory">The config directory to write to</param>
	/// <param name="content">The content of the file</param>
	private static void WriteEngineIni(DirectoryReference configDirectory, string content)
	{
		DirectoryReference.CreateDirectory(configDirectory);
		File.WriteAllText(FileReference.Combine(configDirectory, "DefaultEngine.ini").FullName, content);
		ConfigCache.InvalidateCaches();
	}

	/// <summary>
	/// Creates a tracker that has recorded no keys
	/// </summary>
	/// <param name="arguments">The arguments the tracker reads keys with, or null for the process command line</param>
	/// <returns>The new tracker</returns>
	private static ConfigValueTracker CreateTracker(CommandLineArguments? arguments = null)
	{
		Dictionary<ConfigDependencyKey, IReadOnlyList<string>?> noValues = [];
		return new ConfigValueTracker(noValues, arguments);
	}

	/// <summary>
	/// Writes a tracker to an archive and reads it back
	/// </summary>
	/// <param name="tracker">The tracker to write</param>
	/// <returns>The tracker read back from the archive</returns>
	private static ConfigValueTracker RoundTrip(ConfigValueTracker tracker)
	{
		using MemoryStream stream = new();
		using (BinaryArchiveWriter writer = new(stream))
		{
			tracker.Write(writer);
		}
		using BinaryArchiveReader reader = new(stream.ToArray());
		return new ConfigValueTracker(reader);
	}

	/// <summary>
	/// Checks the values read for a key
	/// </summary>
	/// <param name="actual">The values read, or null if the key is not set</param>
	/// <param name="expected">The values expected</param>
	private static void AssertValues(IReadOnlyList<string>? actual, params string[] expected)
	{
		Assert.IsNotNull(actual);
		CollectionAssert.AreEqual(expected, actual.ToArray());
	}

	[TestMethod]
	public void TestKeyRevalidatesWithTheTrackerArguments()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference projectDirectory = new(testRootDirectory.TemporaryDirectory);
		DirectoryReference configDirectory = DirectoryReference.Combine(projectDirectory, "Config");
		WriteEngineIni(configDirectory, "[S]\nK=1\nJ=1\n");

		ConfigValueTracker tracker = CreateTracker(new CommandLineArguments(["-ini:Engine:[S]:K=9"]));
		Assert.IsTrue(tracker.TryGetValues(ConfigHierarchyType.Engine, projectDirectory, UnrealTargetPlatform.Win64, "S", "K", out IReadOnlyList<string>? overriddenValues));
		AssertValues(overriddenValues, "9");
		Assert.IsTrue(tracker.TryGetValues(ConfigHierarchyType.Engine, projectDirectory, UnrealTargetPlatform.Win64, "S", "J", out IReadOnlyList<string>? fileValues));
		AssertValues(fileValues, "1");

		ConfigValueTracker trackerCopy = RoundTrip(tracker);
		Assert.IsTrue(tracker.IsValid(), "unchanged");
		Assert.IsTrue(trackerCopy.IsValid(), "read back from the archive, unchanged");

		WriteEngineIni(configDirectory, "[S]\nK=5\nJ=1\n");
		Assert.IsTrue(tracker.IsValid(), "after an edit of the key the -ini: argument overrides");
		Assert.IsTrue(trackerCopy.IsValid(), "read back from the archive, after an edit of the key the -ini: argument overrides");

		WriteEngineIni(configDirectory, "[S]\nK=5\nJ=2\n");
		Assert.IsFalse(tracker.IsValid(), "after an edit of a key the arguments do not override");
		Assert.IsFalse(trackerCopy.IsValid(), "read back from the archive, after an edit of a key the arguments do not override");
	}

	[TestMethod]
	public void TestKeyRecordsOnlyArgumentsItsHierarchyReads()
	{
		ConfigDependencyKey key = new(ConfigHierarchyType.Engine, null, UnrealTargetPlatform.Win64, "S", "K", String.Empty, new CommandLineArguments(["-CustomConfig=X", "-NoUBA", "-ini:Game:[S]:K=1", "-INI:Engine:[S]:K=9"]));
		AssertValues(key.Arguments, "-CustomConfig=X", "-INI:Engine:[S]:K=9");

		ConfigDependencyKey selectedArgumentsKey = new(ConfigHierarchyType.Engine, null, UnrealTargetPlatform.Win64, "S", "K", String.Empty, new CommandLineArguments(["-CustomConfig=X", "-INI:Engine:[S]:K=9"]));
		Assert.AreEqual(selectedArgumentsKey, key, "a key read with only the arguments its hierarchy reads");
		Assert.AreEqual(selectedArgumentsKey.GetHashCode(), key.GetHashCode(), "the hash of a key read with only the arguments its hierarchy reads");

		ConfigDependencyKey processKey = new(ConfigHierarchyType.Engine, null, UnrealTargetPlatform.Win64, "S", "K", String.Empty, null);
		ConfigDependencyKey emptyArgumentsKey = new(ConfigHierarchyType.Engine, null, UnrealTargetPlatform.Win64, "S", "K", String.Empty, new CommandLineArguments(["-NoUBA"]));
		AssertValues(emptyArgumentsKey.Arguments);
		Assert.AreNotEqual(processKey, emptyArgumentsKey, "a key read with the process command line and one read with arguments that change nothing");
	}

	[TestMethod]
	public void TestMergedKeysKeepTheirReadContext()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference projectDirectory = new(testRootDirectory.TemporaryDirectory);
		DirectoryReference configDirectory = DirectoryReference.Combine(projectDirectory, "Config");
		WriteEngineIni(configDirectory, "[S]\nA=1\n[N]\nL=1\nM=1\n");

		ConfigValueTracker outerTracker = CreateTracker();
		Assert.IsTrue(outerTracker.TryGetValues(ConfigHierarchyType.Engine, projectDirectory, UnrealTargetPlatform.Win64, "S", "A", out _));

		ConfigValueTracker otherTracker = CreateTracker(new CommandLineArguments(["-ini:Engine:[N]:L=9"]));
		Assert.IsTrue(otherTracker.TryGetValues(ConfigHierarchyType.Engine, projectDirectory, UnrealTargetPlatform.Win64, "N", "L", out IReadOnlyList<string>? overriddenValues));
		AssertValues(overriddenValues, "9");
		Assert.IsTrue(otherTracker.TryGetValues(ConfigHierarchyType.Engine, projectDirectory, UnrealTargetPlatform.Win64, "N", "M", out _));

		outerTracker.Merge(otherTracker);
		ConfigValueTracker outerTrackerCopy = RoundTrip(outerTracker);

		Assert.IsTrue(outerTracker.IsValid(), "unchanged");
		Assert.IsTrue(outerTrackerCopy.IsValid(), "read back from the archive, unchanged");

		WriteEngineIni(configDirectory, "[S]\nA=1\n[N]\nL=5\nM=1\n");
		Assert.IsTrue(outerTracker.IsValid(), "after an edit of a merged key that its arguments override");
		Assert.IsTrue(outerTrackerCopy.IsValid(), "read back from the archive, after an edit of a merged key that its arguments override");

		WriteEngineIni(configDirectory, "[S]\nA=1\n[N]\nL=5\nM=2\n");
		Assert.IsFalse(outerTracker.IsValid(), "after an edit of a merged key");
		Assert.IsFalse(outerTrackerCopy.IsValid(), "read back from the archive, after an edit of a merged key");

		WriteEngineIni(configDirectory, "[S]\nA=1\n[N]\nL=5\nM=1\n");
		Assert.IsTrue(outerTracker.IsValid(), "after the merged key is restored");

		WriteEngineIni(configDirectory, "[S]\nA=2\n[N]\nL=5\nM=1\n");
		Assert.IsFalse(outerTracker.IsValid(), "after an edit of the outer key");
		Assert.IsFalse(outerTrackerCopy.IsValid(), "read back from the archive, after an edit of the outer key");
	}

	[TestMethod]
	public void TestReadSettingsKeysRevalidateWithTheirReadContext()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference projectDirectory = new(testRootDirectory.TemporaryDirectory);
		DirectoryReference configDirectory = DirectoryReference.Combine(projectDirectory, "Config");
		DirectoryReference customConfigDirectory = DirectoryReference.Combine(configDirectory, "Custom", "X");
		WriteEngineIni(configDirectory, "[S]\nK=1\nC=1\n");
		WriteEngineIni(customConfigDirectory, "[S]\nC=2\n");

		Dictionary<ConfigDependencyKey, IReadOnlyList<string>?> configValues = [];
		ReadSettingsTarget target = new();
		ConfigCache.ReadSettings(projectDirectory, UnrealTargetPlatform.Win64, target, configValues, new CommandLineArguments(["-ini:Engine:[S]:K=9"]), "X");
		Assert.AreEqual("9", target.K);
		Assert.AreEqual("2", target.C);

		ConfigValueTracker tracker = new(configValues);
		ConfigValueTracker trackerCopy = RoundTrip(tracker);
		Assert.IsTrue(tracker.IsValid(), "settings keys, unchanged");
		Assert.IsTrue(trackerCopy.IsValid(), "settings keys read back from the archive, unchanged");

		WriteEngineIni(configDirectory, "[S]\nK=5\nC=7\n");
		Assert.IsTrue(tracker.IsValid(), "settings keys after an edit of the base file their read context overrides");
		Assert.IsTrue(trackerCopy.IsValid(), "settings keys read back from the archive, after an edit of the base file their read context overrides");

		WriteEngineIni(customConfigDirectory, "[S]\nC=3\n");
		Assert.IsFalse(tracker.IsValid(), "settings key after an edit of its custom config file");
		Assert.IsFalse(trackerCopy.IsValid(), "settings key read back from the archive, after an edit of its custom config file");
	}

	[TestMethod]
	public void TestSameKeyInFourReadContextsIsTrackedFourTimes()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference projectDirectory = new(testRootDirectory.TemporaryDirectory);
		DirectoryReference configDirectory = DirectoryReference.Combine(projectDirectory, "Config");
		DirectoryReference customConfigDirectory = DirectoryReference.Combine(configDirectory, "Custom", "X");
		WriteEngineIni(configDirectory, "[S]\nK=1\n");
		WriteEngineIni(customConfigDirectory, "[S]\nK=2\n");

		Dictionary<ConfigDependencyKey, IReadOnlyList<string>?> customConfigValues = [];
		ReadSettingsTarget target = new();
		ConfigCache.ReadSettings(projectDirectory, UnrealTargetPlatform.Win64, target, customConfigValues, null, "X");
		Assert.AreEqual("2", target.K);
		ConfigValueTracker outerTracker = new(customConfigValues);

		ConfigValueTracker processTracker = CreateTracker();
		Assert.IsTrue(processTracker.TryGetValues(ConfigHierarchyType.Engine, projectDirectory, UnrealTargetPlatform.Win64, "S", "K", out IReadOnlyList<string>? processValues));
		AssertValues(processValues, "1");

		ConfigValueTracker emptyArgumentsTracker = CreateTracker(new CommandLineArguments([]));
		Assert.IsTrue(emptyArgumentsTracker.TryGetValues(ConfigHierarchyType.Engine, projectDirectory, UnrealTargetPlatform.Win64, "S", "K", out IReadOnlyList<string>? emptyArgumentsValues));
		AssertValues(emptyArgumentsValues, "1");

		ConfigValueTracker argumentsTracker = CreateTracker(new CommandLineArguments(["-ini:Engine:[S]:K=9"]));
		Assert.IsTrue(argumentsTracker.TryGetValues(ConfigHierarchyType.Engine, projectDirectory, UnrealTargetPlatform.Win64, "S", "K", out IReadOnlyList<string>? argumentsValues));
		AssertValues(argumentsValues, "9");

		outerTracker.Merge(processTracker);
		outerTracker.Merge(emptyArgumentsTracker);
		outerTracker.Merge(argumentsTracker);
		ConfigValueTracker outerTrackerCopy = RoundTrip(outerTracker);

		Assert.IsTrue(outerTracker.IsValid(), "one key read in four contexts, unchanged");
		Assert.IsTrue(outerTrackerCopy.IsValid(), "one key read in four contexts, read back from the archive, unchanged");

		WriteEngineIni(customConfigDirectory, "[S]\nK=3\n");
		Assert.IsFalse(outerTracker.IsValid(), "after an edit of the custom config file of the context the others are merged over");
		Assert.IsFalse(outerTrackerCopy.IsValid(), "read back from the archive, after an edit of the custom config file of the context the others are merged over");
	}
}
