// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;

namespace EpicGames.Build.Tests;

/// <summary>
/// Tests for building UBT plugins
/// </summary>
[TestClass]
public sealed class EnumeratePluginsTests
{
	/// <summary>
	/// Deletes the scratch directory of the test
	/// </summary>
	[TestCleanup]
	public void DeleteScratchDirectory()
	{
		try
		{
			DirectoryReference.Delete(_scratchDir, true);
		}
		catch (IOException)
		{
			// A leaked temp directory is not worth failing a test over.
		}
	}

	/// <summary>
	/// Checks that an installed engine loads its enabled prebuilt plugins from their build records, without compiling them and without loading the disabled ones
	/// </summary>
	[TestMethod]
	public void InstalledEngineUsesPrebuiltEnginePluginsWithoutCompiling()
	{
		FileReference enabled = AddPrebuiltEnginePlugin("Enabled");
		AddPrebuiltEnginePlugin("Disabled");

		bool success = PluginsBase.BuildUbtPlugins(null, [enabled], EngineDir, true, null, NullLogger.Instance, out (FileReference ProjectFile, FileReference TargetAssembly)[]? plugins);

		Assert.IsTrue(success);
		Assert.IsNotNull(plugins);
		Assert.IsTrue(plugins.Select(x => x.ProjectFile).SequenceEqual([enabled]));
		Assert.IsTrue(FileReference.Exists(GetRecordFile("Enabled")));
	}

	/// <summary>
	/// Checks that the record of a disabled engine plugin whose target is missing does not stop an installed engine from loading the enabled plugins
	/// </summary>
	[TestMethod]
	public void InstalledEngineIgnoresStaleRecordOfDisabledPlugin()
	{
		FileReference enabled = AddPrebuiltEnginePlugin("Enabled");
		FileReference stale = AddPrebuiltEnginePlugin("Stale");
		FileReference.Delete(FileReference.Combine(stale.Directory, "bin", "Stale.dll"));

		bool success = PluginsBase.BuildUbtPlugins(null, [enabled], EngineDir, true, null, NullLogger.Instance, out (FileReference ProjectFile, FileReference TargetAssembly)[]? plugins);

		Assert.IsTrue(success);
		Assert.IsNotNull(plugins);
		Assert.IsTrue(plugins.Select(x => x.ProjectFile).SequenceEqual([enabled]));
	}

	private readonly DirectoryReference _scratchDir = new(Path.Combine(Path.GetTempPath(), $"EnumeratePluginsTests-{Guid.NewGuid():N}"));

	private DirectoryReference EngineDir => DirectoryReference.Combine(_scratchDir, "Engine");

	/// <summary>
	/// Adds an engine UBT plugin whose target is built, with a build record from an older version.
	/// </summary>
	/// <param name="name">Name of the plugin</param>
	/// <returns>The plugin's project file</returns>
	private FileReference AddPrebuiltEnginePlugin(string name)
	{
		FileReference project = FileReference.Combine(EngineDir, "Plugins", name, "Source", $"{name}.ubtplugin.csproj");
		FileReference target = FileReference.Combine(project.Directory, "bin", $"{name}.dll");
		DirectoryReference.CreateDirectory(target.Directory);
		FileReference.WriteAllText(target, name);

		FileReference recordFile = GetRecordFile(name);
		CsProjBuildRecord record = new()
		{
			// A compile would delete an old record and rebuild the plugin
			Version = CsProjBuildRecord.CurrentVersion - 1,
			ProjectPath = project.MakeRelativeTo(recordFile.Directory),
			TargetPath = target.MakeRelativeTo(project.Directory),
			TargetBuildTime = File.GetLastWriteTime(target.FullName),
		};
		DirectoryReference.CreateDirectory(recordFile.Directory);
		FileReference.WriteAllText(recordFile, JsonSerializer.Serialize(record, CsProjBuildRecordJsonSerializerContext.Default.CsProjBuildRecord));
		return project;
	}

	/// <summary>
	/// Gets the build record file of an engine UBT plugin.
	/// </summary>
	/// <param name="name">Name of the plugin</param>
	/// <returns>The build record file</returns>
	private FileReference GetRecordFile(string name)
	{
		return FileReference.Combine(EngineDir, "Intermediate", "ScriptModules.UBT", $"{name}.ubtplugin.json");
	}
}
