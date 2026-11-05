// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.IO;
using System.Linq;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.DependencyGraphs;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

[TestClass]
public partial class EmbeddedPluginManifestTests
{
	private sealed record EmbeddedEntry(string Name, string Root, string RelativeFileName, int LiteralCount, string Descriptor);

	[GeneratedRegex(@"\{ TEXT\(""([^""]+)""\), EEmbeddedPluginRoot::(\w+), TEXT\(""([^""]+)""\),\n((?:\t\t\t""(?:[^""\\]|\\.)*""\n)+)\t\t\}")]
	private static partial Regex EntryRegex();

	[GeneratedRegex(@"\t\t\t""((?:[^""\\]|\\.)*)""")]
	private static partial Regex LiteralRegex();

	[GeneratedRegex(@"\\(.)")]
	private static partial Regex EscapeRegex();

	[TestMethod]
	public void IncludesDependenciesOfPluginsWithCode()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference engineDirectory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Engine");

		UEBuildPlugin dependency = CreatePlugin(engineDirectory, "Dependency", PluginType.Engine, "{\"FileVersion\": 3}");
		UEBuildPlugin withCode = CreatePlugin(engineDirectory, "WithCode", PluginType.Engine, "{\"FileVersion\": 3, \"Plugins\": [{\"Name\": \"Dependency\", \"Enabled\": true}]}");
		withCode.Dependencies = [dependency];

		List<EmbeddedEntry> entries = Generate([withCode], engineDirectory, null);

		Assert.IsTrue(entries.Select(x => x.Name).SequenceEqual(["Dependency", "WithCode"]));
	}

	[TestMethod]
	public void WritesRootsAndRelativePaths()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testDirectory.TemporaryDirectory);
		DirectoryReference engineDirectory = DirectoryReference.Combine(rootDirectory, "Engine");
		DirectoryReference projectDirectory = DirectoryReference.Combine(rootDirectory, "MyProject");

		UEBuildPlugin enginePlugin = CreatePlugin(engineDirectory, "EnginePlugin", PluginType.Engine, "{\"FileVersion\": 3}");
		UEBuildPlugin projectPlugin = CreatePlugin(projectDirectory, "ProjectPlugin", PluginType.Project, "{\"FileVersion\": 3}");

		List<EmbeddedEntry> entries = Generate([enginePlugin, projectPlugin], engineDirectory, projectDirectory);

		Assert.AreEqual(2, entries.Count);
		Assert.AreEqual(new EmbeddedEntry("EnginePlugin", "Engine", "Plugins/EnginePlugin/EnginePlugin.uplugin", 1, entries[0].Descriptor), entries[0]);
		Assert.AreEqual(new EmbeddedEntry("ProjectPlugin", "Project", "Plugins/ProjectPlugin/ProjectPlugin.uplugin", 1, entries[1].Descriptor), entries[1]);
	}

	[TestMethod]
	public void SkipsPluginsOutsideEngineAndProject()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testDirectory.TemporaryDirectory);
		DirectoryReference engineDirectory = DirectoryReference.Combine(rootDirectory, "Engine");

		UEBuildPlugin externalPlugin = CreatePlugin(DirectoryReference.Combine(rootDirectory, "External"), "ExternalPlugin", PluginType.External, "{\"FileVersion\": 3}");

		List<string> lines = EmbeddedPluginManifest.Generate([externalPlugin], engineDirectory, null, "TestTarget");

		Assert.IsFalse(lines.Any(x => x.Contains("GEmbeddedPluginManifest[]", StringComparison.Ordinal)));
		Assert.IsTrue(lines.Contains("\t\treturn {};"));
	}

	[TestMethod]
	public void EscapesAndSplitsLongDescriptors()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference engineDirectory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Engine");

		const string FriendlyName = "Caf\u00e9 \u20ac";
		string description = new string('x', 10000) + " says \"hi\" from C:\\Path";
		string descriptionJson = description.Replace("\\", "\\\\", StringComparison.Ordinal).Replace("\"", "\\\"", StringComparison.Ordinal);
		UEBuildPlugin plugin = CreatePlugin(engineDirectory, "LongPlugin", PluginType.Engine, $"{{\"FileVersion\": 3, \"FriendlyName\": \"{FriendlyName}\", \"Description\": \"{descriptionJson}\"}}");

		List<string> lines = EmbeddedPluginManifest.Generate([plugin], engineDirectory, null, "TestTarget");
		EmbeddedEntry entry = ParseEntries(lines).Single();

		Assert.IsTrue(lines.All(line => line.All(character => character <= 0x7f)), "Generated source contains non-ASCII characters");
		Assert.IsTrue(entry.LiteralCount > 1, "Long descriptor was not split into multiple literals");

		JsonObject descriptor = JsonObject.Parse(entry.Descriptor);
		Assert.AreEqual(FriendlyName, descriptor.GetStringField("FriendlyName"));
		Assert.AreEqual(description, descriptor.GetStringField("Description"));
	}

	private static UEBuildPlugin CreatePlugin(DirectoryReference baseDirectory, string name, PluginType type, string descriptorJson)
	{
		FileReference pluginFile = FileReference.Combine(baseDirectory, "Plugins", name, $"{name}.uplugin");
		DirectoryReference.CreateDirectory(pluginFile.Directory);
		File.WriteAllText(pluginFile.FullName, descriptorJson);
		return new UEBuildPlugin(new PluginInfo(pluginFile, type), ImmutableArray<DependencyGraphNode>.Empty);
	}

	private static List<EmbeddedEntry> Generate(IEnumerable<UEBuildPlugin> pluginsWithCode, DirectoryReference engineDirectory, DirectoryReference? projectDirectory)
	{
		return ParseEntries(EmbeddedPluginManifest.Generate(pluginsWithCode, engineDirectory, projectDirectory, "TestTarget"));
	}

	private static List<EmbeddedEntry> ParseEntries(List<string> lines)
	{
		string source = String.Join("\n", lines) + "\n";
		List<EmbeddedEntry> entries = [];
		foreach (Match match in EntryRegex().Matches(source))
		{
			List<string> literals = [.. LiteralRegex().Matches(match.Groups[4].Value).Select(x => EscapeRegex().Replace(x.Groups[1].Value, "$1"))];
			entries.Add(new EmbeddedEntry(match.Groups[1].Value, match.Groups[2].Value, match.Groups[3].Value, literals.Count, String.Concat(literals)));
		}
		return entries;
	}
}
