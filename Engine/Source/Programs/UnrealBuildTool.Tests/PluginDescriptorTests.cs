// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests
{
	[TestClass]
	public class PluginDescriptorTests
	{
		private static DirectoryReference? s_tempDirectory;

		private static DirectoryReference CreateTempDir()
		{
			string tempDir = Path.Join(Path.GetTempPath(), "epicgames-core-tests-" + Guid.NewGuid().ToString()[..8]);
			Directory.CreateDirectory(tempDir);
			return new DirectoryReference(tempDir);
		}

		[ClassInitialize]
		public static void Setup(TestContext _)
		{
			PluginDescriptorTests.s_tempDirectory = CreateTempDir();
		}

		[ClassCleanup]
		public static void TearDown()
		{
			if (s_tempDirectory != null && Directory.Exists(PluginDescriptorTests.s_tempDirectory.FullName))
			{
				Directory.Delete(PluginDescriptorTests.s_tempDirectory.FullName, true);
			}
		}

		[TestMethod]
		public void ReadPluginCustomFields()
		{
			string json = CreateUPluginWithCustomFields();
			string filename = "CustomFields.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor.FromFile(fileToWrite);
		}

		[TestMethod]
		public void ReadUpluginMissingFileVersion()
		{
			string json = CreateUpluginWithMissingVersion();
			string filename = "MissingFileVersionField.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			Assert.ThrowsExactly<BuildException>(() => PluginDescriptor.FromFile(fileToWrite));
		}

		[TestMethod]
		public void ReadUpluginInvalidVersion()
		{
			string json = CreateUpluginWithInvalidVersion();
			string filename = "InvalidFileVersionField.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			Assert.ThrowsExactly<BuildException>(() => PluginDescriptor.FromFile(fileToWrite));
		}

		[TestMethod]
		public void Save2CustomFieldsMissingDefaults()
		{
			string json = CreateUPluginWithCustomFields();
			string filename = "CustomFields-Save.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);
			string fileToSave = GetAbsolutePathToTempFile("CustomFields-SaveResults.uplugin");
			descriptor.Save2(fileToSave);

			string saveContents = File.ReadAllText(fileToSave);
			JsonObject writtenObject = JsonObject.Parse(json);
			JsonObject savedObject = JsonObject.Parse(saveContents);
			IEnumerable<string> writtenObjectKeys = writtenObject.KeyNames;
			// At this point, the written object should contain all the custom fields 
			// The saved object should have all the custom fields as well as the missing default fields appended
			// This means we can't do a simple equality check to see if the objects are the same 
			// We check to make sure that all of the keys in the written object exist in the saved object as a short hand to check that all the custom fields have been saved and carried over to the saved object 
			foreach (string key in writtenObjectKeys)
			{
				Assert.IsTrue(savedObject.ContainsField(key));
			}
		}

		[TestMethod]
		public void Save2DefaultFields()
		{
			string json = CreateUpluginWithDefaultFields();
			string filename = "DefaultFields-Save.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);
			string fileToSave = GetAbsolutePathToTempFile("DefaultFields-SaveResults.uplugin");
			descriptor.Save2(fileToSave);
			string saveContents = File.ReadAllText(fileToSave);

			// Nothing should change between the format of the json and what was written to disk 
			Assert.AreEqual(json, saveContents);
		}

		[TestMethod]
		public void Save2PluginGameFeatureActivation()
		{
			string json = CreateUpluginWithGameFeatureActivation();
			string filename = "GameFeatureActivation-Save.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);
			string fileToSave = GetAbsolutePathToTempFile("GameFeatureActivation-Save.uplugin");
			descriptor.Save2(fileToSave);
			string saveContents = File.ReadAllText(fileToSave);

			// Nothing should change between the format of the json and what was written to disk 
			Assert.AreEqual(json, saveContents);
		}

		[TestMethod]
		public void Save2CompareWithSave()
		{
			string json = CreateUpluginWithDefaultFields();
			string filename = "DefaultFields-Save2.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);

			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);
			string fileToSave = GetAbsolutePathToTempFile("DefaultFields-SaveResults.uplugin");
			string fileToSave2 = GetAbsolutePathToTempFile("DefaultFields-Save2Results.uplugin");
			descriptor.Save2(fileToSave);
			descriptor.Save2(fileToSave2);

			string saveContents = File.ReadAllText(fileToSave);
			string save2Contents = File.ReadAllText(fileToSave2);

			// Nothing should change between the format of the json and what was written to disk 
			Assert.AreEqual(saveContents, save2Contents);
		}

		[TestMethod]
		public void TestPlugin_True_WhenFieldSet()
		{
			string json = CreateUpluginWithTestPlugin(true);
			string filename = "TestPlugin-True.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);
			Assert.IsTrue(descriptor.TestPlugin);
		}

		[TestMethod]
		public void TestPlugin_False_WhenAbsent()
		{
			string json = CreateUpluginWithTestPlugin(false);
			string filename = "TestPlugin-Absent.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);
			Assert.IsFalse(descriptor.TestPlugin);
		}

		[TestMethod]
		public void TestPlugin_RoundTrip_DoesNotInjectFields()
		{
			string json = CreateUpluginWithTestPlugin(true);
			string filename = "TestPlugin-RoundTrip.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);

			string fileToSave = GetAbsolutePathToTempFile("TestPlugin-RoundTripResults.uplugin");
			descriptor.Save2(fileToSave);
			string saveContents = File.ReadAllText(fileToSave);

			// TestPlugin must persist, and no EnabledByDefault should be injected that the source did not contain.
			Assert.IsTrue(saveContents.Contains("TestPlugin", StringComparison.Ordinal));
			Assert.IsFalse(saveContents.Contains("EnabledByDefault", StringComparison.Ordinal));
		}

		[TestMethod]
		public void TestPlugin_RoundTrip_NoExplicitlyLoadedInjected()
		{
			string json = CreateUpluginWithTestPlugin(true, false);
			string filename = "TestPlugin-NoExplicitlyLoaded.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);

			string fileToSave = GetAbsolutePathToTempFile("TestPlugin-NoExplicitlyLoadedResults.uplugin");
			descriptor.Save2(fileToSave);
			string saveContents = File.ReadAllText(fileToSave);

			// A pure test plugin must inject neither EnabledByDefault nor ExplicitlyLoaded.
			Assert.IsTrue(saveContents.Contains("TestPlugin", StringComparison.Ordinal));
			Assert.IsFalse(saveContents.Contains("EnabledByDefault", StringComparison.Ordinal));
			Assert.IsFalse(saveContents.Contains("ExplicitlyLoaded", StringComparison.Ordinal));
		}

		[TestMethod]
		public void MergeModules_True_WhenFieldSet()
		{
			string json = CreateUpluginWithMergeModules(true);
			string filename = "MergeModules-True.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);
			Assert.IsTrue(descriptor.MergeModules);
		}

		[TestMethod]
		public void MergeModules_False_WhenAbsent()
		{
			string json = CreateUpluginWithMergeModules(false);
			string filename = "MergeModules-Absent.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);
			Assert.IsFalse(descriptor.MergeModules);
		}

		[TestMethod]
		public void MergeModules_RoundTrip_Preserved()
		{
			string json = CreateUpluginWithMergeModules(true);
			string filename = "MergeModules-RoundTrip.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);

			string fileToSave = GetAbsolutePathToTempFile("MergeModules-RoundTripResults.uplugin");
			descriptor.Save2(fileToSave);

			Assert.IsTrue(File.ReadAllText(fileToSave).Contains("MergeModules", StringComparison.Ordinal));
			Assert.IsTrue(PluginDescriptor.FromFile(new FileReference(fileToSave)).MergeModules);
		}

		[TestMethod]
		public void MergeModules_ExplicitFalse_ReadsFalseAndIsStripped()
		{
			string json = CreateUpluginWithMergeModules(false).Replace(@"""Category"": ""Testing"",",
				@"""Category"": ""Testing"",
					""MergeModules"": false,", StringComparison.Ordinal);
			string filename = "MergeModules-ExplicitFalse.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);
			Assert.IsFalse(descriptor.MergeModules);

			string fileToSave = GetAbsolutePathToTempFile("MergeModules-ExplicitFalseResults.uplugin");
			descriptor.Save2(fileToSave);

			// Save2 mutates the source json, so an explicit false must be removed rather than left behind.
			string saveContents = File.ReadAllText(fileToSave);
			Assert.IsFalse(saveContents.Contains("MergeModules", StringComparison.Ordinal));
		}

		[TestMethod]
		public void MergeModules_RoundTrip_NotInjectedWhenAbsent()
		{
			string json = CreateUpluginWithMergeModules(false);
			string filename = "MergeModules-NotInjected.uplugin";
			FileReference fileToWrite = CreateTempUPluginFile(filename, json);
			PluginDescriptor descriptor = PluginDescriptor.FromFile(fileToWrite);

			string fileToSave = GetAbsolutePathToTempFile("MergeModules-NotInjectedResults.uplugin");
			descriptor.Save2(fileToSave);

			Assert.IsFalse(File.ReadAllText(fileToSave).Contains("MergeModules", StringComparison.Ordinal));
		}

		private static string GetAbsolutePathToTempFile(string fileName)
		{
			return String.IsNullOrEmpty(fileName) || s_tempDirectory == null ? "" : Path.Join(s_tempDirectory.FullName, fileName);
		}

		private static FileReference CreateTempUPluginFile(string fileName, string fileContent)
		{
			string extension = Path.GetExtension(fileName);
			Debug.Assert(!String.IsNullOrEmpty(extension));
			Debug.Assert(extension == ".uplugin");
			string inputFile = Path.Join(s_tempDirectory?.FullName, fileName);
			FileReference inputFileReference = new(inputFile);
			File.WriteAllText(inputFile, fileContent);
			return inputFileReference;
		}

		private static string CreateUPluginWithCustomFields()
		{
			string json = @"
				{
					""FileVersion"": 3,
					""CanContainContent"": true,
					""ExplicitlyLoaded"": true,
					""EnabledByDefault"": false,
					""EditorCustomVirtualPath"": ""MyPlugin"",
					""CustomField1"": ""400.0"",
					""CustomField2"": ""CustomValue2"",
					""CustomField3"": false,
					""Modules"": [
						{
							""Name"": ""Module1"",
							""Type"": ""Runtime"",
							""LoadingPhase"": ""Default""
						},
						{
							""Name"": ""Module2"",
							""Type"": ""ClientOnly"",
							""LoadingPhase"": ""Default""
						}
					],
					""Plugins"": [
						{
							""Name"": ""Plugin1"",
							""Enabled"": true
						},
						{
							""Name"": ""Plugin2"",
							""Enabled"": true
						},
						{
							""Name"": ""Plugin3"",
							""Enabled"": true
						},
						{
							""Name"": ""Plugin4"",
							""Enabled"": true
						},
						{
							""Name"": ""Plugin5"",
							""Enabled"": true
						}
					]
				}";

			return FixVerbatimStringIdentation(json);
		}

		private static string CreateUpluginWithDefaultFields()
		{
			string json = @"
				{
					""FileVersion"": 3,
					""Version"": 1,
					""VersionName"": ""1.0"",
					""FriendlyName"": ""Enhanced Input"",
					""Description"": ""Input handling that allows for contextual and dynamic mappings."",
					""Category"": ""Input"",
					""CreatedBy"": ""Epic Games, Inc."",
					""CreatedByURL"": ""https://epicgames.com"",
					""DocsURL"": ""https://docs.unrealengine.com/en-US/enhanced-input-in-unreal-engine/"",
					""MarketplaceURL"": """",
					""SupportURL"": """",
					""EnabledByDefault"": true,
					""CanContainContent"": false,
					""IsBetaVersion"": false,
					""Installed"": false,
					""Modules"": [
						{
							""Name"": ""EnhancedInput"",
							""Type"": ""Runtime"",
							""LoadingPhase"": ""PreDefault""
						},
						{
							""Name"": ""InputBlueprintNodes"",
							""Type"": ""UncookedOnly"",
							""LoadingPhase"": ""Default""
						},
						{
							""Name"": ""InputEditor"",
							""Type"": ""Editor"",
							""LoadingPhase"": ""Default""
						}
					]
				}";

			return FixVerbatimStringIdentation(json);
		}

		private static string CreateUpluginWithMissingVersion()
		{
			string json = @"
				{ 
					""CustomField1"": ""Value1""
				}";
			return FixVerbatimStringIdentation(json);
		}

		private static string CreateUpluginWithInvalidVersion()
		{
			string json = @"
				{ 
					""FileVersion"": 4
				}";
			return FixVerbatimStringIdentation(json);
		}

		private static string CreateUpluginWithGameFeatureActivation()
		{
			string json = @"
				{
					""FileVersion"": 3,
					""Version"": 1,
					""VersionName"": """",
					""FriendlyName"": """",
					""Description"": """",
					""Category"": """",
					""CreatedBy"": """",
					""CreatedByURL"": """",
					""DocsURL"": """",
					""MarketplaceURL"": """",
					""SupportURL"": """",
					""CanContainContent"": true,
					""ExplicitlyLoaded"": true,
					""EnabledByDefault"": false,
					""EditorCustomVirtualPath"": ""MyPlugin"",
					""Modules"": [
						{
							""Name"": ""Module1"",
							""Type"": ""Runtime"",
							""LoadingPhase"": ""Default""
						},
						{
							""Name"": ""Module2"",
							""Type"": ""ClientOnly"",
							""LoadingPhase"": ""Default""
						}
					],
					""Plugins"": [
						{
							""Name"": ""Plugin1"",
							""Enabled"": true
						},
						{
							""Name"": ""Plugin2"",
							""Enabled"": true,
							""Activate"": true
						},
						{
							""Name"": ""Plugin3"",
							""Enabled"": true,
							""Optional"": true,
							""Activate"": true
						},
						{
							""Name"": ""Plugin4"",
							""Enabled"": true,
							""Optional"": true
						}
					]
				}";
			return FixVerbatimStringIdentation(json);
		}

		private static string CreateUpluginWithTestPlugin(bool includeTestPlugin, bool includeExplicitlyLoaded = true)
		{
			string explicitlyLoadedField = includeExplicitlyLoaded ? @"
					""ExplicitlyLoaded"": true," : "";
			string testPluginField = includeTestPlugin ? @"
					""TestPlugin"": true," : "";
			string json = $@"
				{{
					""FileVersion"": 3,
					""FriendlyName"": ""C"",
					""Description"": ""c"",
					""Category"": ""Testing"",
					""CanContainContent"": false,{explicitlyLoadedField}{testPluginField}
					""Modules"": [
						{{
							""Name"": ""C"",
							""Type"": ""Runtime"",
							""LoadingPhase"": ""Default""
						}}
					]
				}}";
			return FixVerbatimStringIdentation(json);
		}

		private static string CreateUpluginWithMergeModules(bool includeMergeModules)
		{
			string mergeModulesField = includeMergeModules ? @"
					""MergeModules"": true," : "";
			string json = $@"
				{{
					""FileVersion"": 3,
					""FriendlyName"": ""Merged"",
					""Description"": ""m"",
					""Category"": ""Testing"",
					""CanContainContent"": false,{mergeModulesField}
					""Modules"": [
						{{
							""Name"": ""MergedRuntime"",
							""Type"": ""Runtime"",
							""LoadingPhase"": ""Default""
						}},
						{{
							""Name"": ""MergedEditor"",
							""Type"": ""Editor"",
							""LoadingPhase"": ""Default""
						}}
					]
				}}";
			return FixVerbatimStringIdentation(json);
		}

		private static string FixVerbatimStringIdentation(string verbatimString)
		{
			if (String.IsNullOrEmpty(verbatimString))
			{
				return verbatimString;
			}
			string[] lines = verbatimString.Split([Environment.NewLine], StringSplitOptions.None);
			StringBuilder jsonStringBuilder = new();
			int numberOfTabs = 0;
			bool foundTabLevel = false;
			foreach (string line in lines)
			{
				// Should only apply to the first line. Skip 
				if (String.IsNullOrEmpty(line))
				{
					continue;
				}
				// Now we're on the first line with the { we're just going to assume that this is the first line 
				if (!foundTabLevel)
				{
					numberOfTabs = line.TakeWhile(x => x == '\t').Count();
					foundTabLevel = true;
				}
				jsonStringBuilder.AppendLine(line.Substring(numberOfTabs));
			}
			return jsonStringBuilder.ToString();
		}
	}
}
