// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;
using JsonObject = EpicGames.Core.JsonObject;

namespace UnrealBuildTool.Tests;

[TestClass]
public partial class EmbeddedPluginManifestTests
{
	private const string EmptyDescriptor = "{\"FileVersion\": 3}";

	private sealed record EmbeddedEntry(string Name, string Root, string RelativeFileName, string Descriptor);

	[GeneratedRegex(@"0x([0-9a-f]{2}),")]
	private static partial Regex ByteRegex();

	[TestMethod]
	public void EmbedsDependencies()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference engineDirectory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Engine");

		UEBuildPlugin dependency = CreatePlugin(engineDirectory, "Dependency", PluginType.Engine, EmptyDescriptor);
		UEBuildPlugin plugin = CreatePlugin(engineDirectory, "Plugin", PluginType.Engine, "{\"FileVersion\": 3, \"Plugins\": [{\"Name\": \"Dependency\", \"Enabled\": true}]}");
		plugin.Dependencies = [dependency];

		List<EmbeddedEntry> entries = Generate([plugin], engineDirectory, null);

		Assert.IsTrue(entries.Select(x => x.Name).SequenceEqual(["Dependency", "Plugin"]));
	}

	[TestMethod]
	public void SkipsDependenciesThatCannotBeEmbedded()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testDirectory.TemporaryDirectory);
		DirectoryReference engineDirectory = DirectoryReference.Combine(rootDirectory, "Engine");
		DirectoryReference projectDirectory = DirectoryReference.Combine(rootDirectory, "MyProject");

		UEBuildPlugin external = CreatePlugin(DirectoryReference.Combine(rootDirectory, "External"), "External", PluginType.External, EmptyDescriptor);
		UEBuildPlugin gameFeature = CreatePluginAt(FileReference.Combine(projectDirectory, "Plugins", "GameFeatures", "GameFeature", "GameFeature.uplugin"), PluginType.Project, EmptyDescriptor);
		UEBuildPlugin additional = CreatePlugin(DirectoryReference.Combine(projectDirectory, "ExtraPlugins"), "Additional", PluginType.External, EmptyDescriptor);
		UEBuildPlugin extended = CreatePlugin(engineDirectory, "Extended", PluginType.Engine, EmptyDescriptor);
		extended.ChildFiles.Add(FileReference.Combine(engineDirectory, "Platforms", "Win64", "Plugins", "Extended", "Extended_Win64.uplugin"));
		UEBuildPlugin plugin = CreatePlugin(projectDirectory, "Plugin", PluginType.Project, EmptyDescriptor);
		plugin.Dependencies = [external, gameFeature, additional, extended];

		List<EmbeddedEntry> entries = Generate([plugin], engineDirectory, projectDirectory, ["Win64"], [DirectoryReference.Combine(projectDirectory, "ExtraPlugins")]);

		Assert.IsTrue(entries.Select(x => x.Name).SequenceEqual(["Plugin"]));
	}

	[TestMethod]
	public void WritesRootsAndRelativePaths()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference engineDirectory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Engine");
		DirectoryReference projectDirectory = DirectoryReference.Combine(engineDirectory, "Samples", "MyProject");

		UEBuildPlugin enginePlugin = CreatePlugin(engineDirectory, "EnginePlugin", PluginType.Engine, EmptyDescriptor);
		UEBuildPlugin projectPlugin = CreatePlugin(projectDirectory, "ProjectPlugin", PluginType.Project, EmptyDescriptor);

		List<EmbeddedEntry> entries = Generate([enginePlugin, projectPlugin], engineDirectory, projectDirectory);

		Assert.AreEqual(2, entries.Count);
		Assert.AreEqual(("EnginePlugin", "Engine", "Plugins/EnginePlugin/EnginePlugin.uplugin"), (entries[0].Name, entries[0].Root, entries[0].RelativeFileName));
		Assert.AreEqual(("ProjectPlugin", "Project", "Plugins/ProjectPlugin/ProjectPlugin.uplugin"), (entries[1].Name, entries[1].Root, entries[1].RelativeFileName));
	}

	[TestMethod]
	public void ThrowsForPluginsOutsideEngineAndProject()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testDirectory.TemporaryDirectory);
		DirectoryReference engineDirectory = DirectoryReference.Combine(rootDirectory, "Engine");

		UEBuildPlugin external = CreatePlugin(DirectoryReference.Combine(rootDirectory, "External"), "External", PluginType.External, EmptyDescriptor);

		Assert.ThrowsExactly<BuildException>(() => Generate([external], engineDirectory, null));
	}

	[TestMethod]
	public void ThrowsForGameFeaturePlugins()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testDirectory.TemporaryDirectory);
		DirectoryReference engineDirectory = DirectoryReference.Combine(rootDirectory, "Engine");
		DirectoryReference projectDirectory = DirectoryReference.Combine(rootDirectory, "MyProject");

		UEBuildPlugin gameFeature = CreatePluginAt(FileReference.Combine(projectDirectory, "Plugins", "GameFeatures", "GameFeature", "GameFeature.uplugin"), PluginType.Project, EmptyDescriptor);

		Assert.ThrowsExactly<BuildException>(() => Generate([gameFeature], engineDirectory, projectDirectory));
	}

	[TestMethod]
	public void ThrowsForPluginsInAdditionalPluginDirectories()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference rootDirectory = new(testDirectory.TemporaryDirectory);
		DirectoryReference engineDirectory = DirectoryReference.Combine(rootDirectory, "Engine");
		DirectoryReference projectDirectory = DirectoryReference.Combine(rootDirectory, "MyProject");
		DirectoryReference additionalPluginDirectory = DirectoryReference.Combine(projectDirectory, "ExtraPlugins");

		UEBuildPlugin additional = CreatePlugin(additionalPluginDirectory, "Additional", PluginType.External, EmptyDescriptor);

		Assert.ThrowsExactly<BuildException>(() => Generate([additional], engineDirectory, projectDirectory, null, [additionalPluginDirectory]));
	}

	[TestMethod]
	public void ThrowsForPlatformExtensionsOfTheTargetPlatform()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference engineDirectory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Engine");

		UEBuildPlugin plugin = CreatePlugin(engineDirectory, "Plugin", PluginType.Engine, EmptyDescriptor);
		plugin.ChildFiles.Add(FileReference.Combine(engineDirectory, "Platforms", "Android", "Plugins", "Plugin", "Plugin_Android.uplugin"));

		Assert.AreEqual(1, Generate([plugin], engineDirectory, null, ["Win64", "Desktop"]).Count);

		plugin.ChildFiles.Add(FileReference.Combine(engineDirectory, "Platforms", "Desktop", "Plugins", "Plugin", "Plugin_Desktop.uplugin"));

		Assert.ThrowsExactly<BuildException>(() => Generate([plugin], engineDirectory, null, ["Win64", "Desktop"]));
	}

	[TestMethod]
	public void KeepsFieldsAndPlatformsUnknownToUnrealBuildTool()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference engineDirectory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Engine");

		UEBuildPlugin plugin = CreatePlugin(engineDirectory, "Plugin", PluginType.Engine, "{\"FileVersion\": 3, \"VerseScope\": \"PublicAPI\", \"Modules\": [{\"Name\": \"Runtime\", \"Type\": \"Runtime\", \"PlatformAllowList\": [\"Win64\", \"FuturePlatform\"]},],}");

		JsonNode descriptor = JsonNode.Parse(Generate([plugin], engineDirectory, null).Single().Descriptor)!;

		Assert.AreEqual("PublicAPI", (string?)descriptor["VerseScope"]);
		Assert.IsTrue(descriptor["Modules"]![0]!["PlatformAllowList"]!.AsArray().Select(x => (string?)x).SequenceEqual(["Win64", "FuturePlatform"]));
	}

	[TestMethod]
	public void RemovesDisabledModules()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference engineDirectory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Engine");

		UEBuildPlugin plugin = CreatePlugin(engineDirectory, "Plugin", PluginType.Engine, "{\"FileVersion\": 3, \"Modules\": [{\"Name\": \"Kept\", \"Type\": \"Runtime\"}, {\"name\": \"Disabled\", \"Type\": \"Runtime\"}]}");
		Dictionary<string, IEnumerable<string>> disabledPluginModules = new() { ["Plugin"] = ["disabled"] };

		List<string> lines = EmbeddedPluginManifest.Generate([plugin], engineDirectory, null, [], [], disabledPluginModules);
		JsonNode descriptor = JsonNode.Parse(ParseManifest(lines).Single().Descriptor)!;

		Assert.IsTrue(descriptor["Modules"]!.AsArray().Select(x => (string?)x!["Name"]).SequenceEqual(["Kept"]));
	}

	[TestMethod]
	public void ReturnsEmptyManifestWithoutPlugins()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference engineDirectory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Engine");

		List<string> lines = EmbeddedPluginManifest.Generate([], engineDirectory, null, [], [], new Dictionary<string, IEnumerable<string>>());

		Assert.IsFalse(lines.Any(x => x.Contains("GEmbeddedPluginManifest[]", StringComparison.Ordinal)));
		Assert.IsTrue(lines.Contains("\t\treturn {};"));
	}

	[TestMethod]
	public void KeepsSourceAscii()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference engineDirectory = DirectoryReference.Combine(new DirectoryReference(testDirectory.TemporaryDirectory), "Engine");

		const string FriendlyName = "Caf\u00e9 \u20ac";
		string description = new string('x', 10000) + " says \"hi\" from C:\\Path";
		string descriptionJson = description.Replace("\\", "\\\\", StringComparison.Ordinal).Replace("\"", "\\\"", StringComparison.Ordinal);
		UEBuildPlugin plugin = CreatePlugin(engineDirectory, "LongPlugin", PluginType.Engine, $"{{\"FileVersion\": 3, \"FriendlyName\": \"{FriendlyName}\", \"Description\": \"{descriptionJson}\"}}");

		List<string> lines = EmbeddedPluginManifest.Generate([plugin], engineDirectory, null, [], [], new Dictionary<string, IEnumerable<string>>());
		Assert.IsTrue(lines.All(line => line.All(character => character <= 0x7f)), "Generated source contains non-ASCII characters");

		JsonObject descriptor = JsonObject.Parse(ParseManifest(lines).Single().Descriptor);
		Assert.AreEqual(FriendlyName, descriptor.GetStringField("FriendlyName"));
		Assert.AreEqual(description, descriptor.GetStringField("Description"));
	}

	private static UEBuildPlugin CreatePlugin(DirectoryReference baseDirectory, string name, PluginType type, string descriptorJson)
	{
		return CreatePluginAt(FileReference.Combine(baseDirectory, "Plugins", name, $"{name}.uplugin"), type, descriptorJson);
	}

	private static UEBuildPlugin CreatePluginAt(FileReference pluginFile, PluginType type, string descriptorJson)
	{
		DirectoryReference.CreateDirectory(pluginFile.Directory);
		File.WriteAllText(pluginFile.FullName, descriptorJson);
		return new UEBuildPlugin(new PluginInfo(pluginFile, type), []);
	}

	private static List<EmbeddedEntry> Generate(IEnumerable<UEBuildPlugin> plugins, DirectoryReference engineDirectory, DirectoryReference? projectDirectory, IReadOnlyList<string>? childPluginSuffixes = null, IEnumerable<DirectoryReference>? additionalPluginDirectories = null)
	{
		return ParseManifest(EmbeddedPluginManifest.Generate(plugins, engineDirectory, projectDirectory, additionalPluginDirectories ?? [], childPluginSuffixes ?? [], new Dictionary<string, IEnumerable<string>>()));
	}

	private static List<EmbeddedEntry> ParseManifest(List<string> lines)
	{
		string source = String.Join("\n", lines);
		int dataStart = source.IndexOf("GEmbeddedPluginManifest[] =", StringComparison.Ordinal);
		if (dataStart < 0)
		{
			return [];
		}
		int dataEnd = source.IndexOf("};", dataStart, StringComparison.Ordinal);
		byte[] data = [.. ByteRegex().Matches(source[dataStart..dataEnd]).Select(x => Byte.Parse(x.Groups[1].Value, NumberStyles.HexNumber, CultureInfo.InvariantCulture))];

		List<EmbeddedEntry> entries = [];
		foreach (string line in Encoding.UTF8.GetString(data).Split('\n', StringSplitOptions.RemoveEmptyEntries))
		{
			string[] fields = line.Split('\t');
			Assert.AreEqual(4, fields.Length, $"Malformed manifest line: {line}");
			entries.Add(new EmbeddedEntry(fields[0], fields[1], fields[2], fields[3]));
		}
		return entries;
	}
}
