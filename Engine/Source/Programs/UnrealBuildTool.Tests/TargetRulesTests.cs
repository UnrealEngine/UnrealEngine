// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests
{
	[TestClass]
	public class TargetRulesTests
	{
		[TestMethod]
		public void TestTargetRequiresUniqueEnvironmentFirstOrder()
		{
			DirectoryReference testStubsDirectory = TestDirs.Stubs;

			// Generate ephemeral TargetRules & uproject files
			using (SafeTestDirectory testRootDirectory = TestDirs.Create())
			using (SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(Path.Combine(testRootDirectory.TemporaryDirectory, "Source")))
			using (SafeTestFile testEditorTargetTestFile = new(File.ReadAllText(Path.Combine(testStubsDirectory.FullName, "TargetStubs", "TestStubEditor.Target.ubttest")), "TestStubEditor.Target.cs", testSourceDirectory.TemporaryDirectory))
			using (SafeTestFile testUprojectTestFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory))
			{
				FileReference testUproject = new(testUprojectTestFile.TemporaryFile);

				// Generate rules assembly & subsequent targets
				RulesAssembly generatedTestRulesAssembly = RulesCompiler.CreateTargetRulesAssembly(testUproject, "TestStubEditor", false, false, false, null, false, new TestLogger());
				TargetRules testTargetRules = generatedTestRulesAssembly.CreateTargetRules("TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, null, new TestLogger());
				string? baseTarget = null;

				// Do not mutate the object
				{
					bool result = testTargetRules.RequiresUniqueEnvironment(generatedTestRulesAssembly, null, [], out baseTarget);

					Assert.IsFalse(result);
				}

				// Mutate the object against a RequiresUniqueEnvironment
				{
					WarningLevel preWarningLevel = testTargetRules.CppCompileWarningSettings.ShadowVariableWarningLevel;
					testTargetRules.CppCompileWarningSettings.ShadowVariableWarningLevel = WarningLevel.Warning;
					bool result = testTargetRules.RequiresUniqueEnvironment(generatedTestRulesAssembly, null, [], out baseTarget);

					Assert.IsTrue(result);

					testTargetRules.CppCompileWarningSettings.ShadowVariableWarningLevel = preWarningLevel;
				}

				// Mutate the object against a RequiresUniqueEnvironment (Clang only)
				{
					WarningLevel preWarningLevel = testTargetRules.CppCompileWarningSettings.NonTrivialMemAccessWarningLevel;
					testTargetRules.CppCompileWarningSettings.NonTrivialMemAccessWarningLevel = WarningLevel.Warning;
					bool result = testTargetRules.RequiresUniqueEnvironment(generatedTestRulesAssembly, null, [], out baseTarget);

					Assert.IsTrue(result);

					testTargetRules.CppCompileWarningSettings.NonTrivialMemAccessWarningLevel = preWarningLevel;
				}

				// Mutate the object against a RequiresUniqueEnvironment (Default warning set)
				{
					WarningLevel preWarningLevel = testTargetRules.CppCompileWarningSettings.DeprecationWarningLevel;
					testTargetRules.CppCompileWarningSettings.DeprecationWarningLevel = WarningLevel.Error;
					bool result = testTargetRules.RequiresUniqueEnvironment(generatedTestRulesAssembly, null, [], out baseTarget);

					Assert.IsTrue(result);

					testTargetRules.CppCompileWarningSettings.DeprecationWarningLevel = WarningLevel.Warning;
					result = testTargetRules.RequiresUniqueEnvironment(generatedTestRulesAssembly, null, [], out baseTarget);

					Assert.IsFalse(result);

					testTargetRules.CppCompileWarningSettings.DeprecationWarningLevel = preWarningLevel;
				}

				// Mutate the object against a RequiresUniqueEnvironment, and set bOverrideBuildEnvironment=true
				{
					WarningLevel preWarningLevel = testTargetRules.CppCompileWarningSettings.ShadowVariableWarningLevel;
					testTargetRules.CppCompileWarningSettings.ShadowVariableWarningLevel = WarningLevel.Warning;
					testTargetRules.bOverrideBuildEnvironment = true;

					bool result = testTargetRules.RequiresUniqueEnvironment(generatedTestRulesAssembly, null, [], out baseTarget);

					Assert.IsFalse(result);

					testTargetRules.CppCompileWarningSettings.ShadowVariableWarningLevel = preWarningLevel;
				}
			}
		}

		/// <summary>
		/// A TargetRules sub-object only receives command line arguments and config file settings if its member
		/// is marked [ConfigSubObject], because that is what puts it in GetConfigurableObjects().
		/// </summary>
		[TestMethod]
		public void TestAutoRTFMSettingsAreConfigurable()
		{
			DirectoryReference testStubsDirectory = TestDirs.Stubs;

			// Generate ephemeral TargetRules & uproject files
			using (SafeTestDirectory testRootDirectory = TestDirs.Create())
			using (SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(Path.Combine(testRootDirectory.TemporaryDirectory, "Source")))
			using (SafeTestFile testEditorTargetTestFile = new(File.ReadAllText(Path.Combine(testStubsDirectory.FullName, "TargetStubs", "TestStubEditor.Target.ubttest")), "TestStubEditor.Target.cs", testSourceDirectory.TemporaryDirectory))
			using (SafeTestFile testUprojectTestFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory))
			{
				FileReference testUproject = new(testUprojectTestFile.TemporaryFile);
				RulesAssembly generatedTestRulesAssembly = RulesCompiler.CreateTargetRulesAssembly(testUproject, "TestStubEditor", false, false, false, null, false, new TestLogger());

				{
					TargetRules defaultTargetRules = generatedTestRulesAssembly.CreateTargetRules("TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, null, new TestLogger());

					Assert.IsFalse(defaultTargetRules.AutoRTFM.EnableModuleDefaults);
				}

				{
					CommandLineArguments arguments = new(["-AutoRTFMModuleDefaults"]);
					TargetRules enabledTargetRules = generatedTestRulesAssembly.CreateTargetRules("TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, arguments, new TestLogger());

					Assert.IsTrue(enabledTargetRules.AutoRTFM.EnableModuleDefaults);
					Assert.IsFalse(arguments.GetUnusedArguments().Any());
				}

				{
					CommandLineArguments arguments = new(["-NoAutoRTFMModuleDefaults"]);
					TargetRules disabledTargetRules = generatedTestRulesAssembly.CreateTargetRules("TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, arguments, new TestLogger());

					Assert.IsFalse(disabledTargetRules.AutoRTFM.EnableModuleDefaults);
					Assert.IsFalse(arguments.GetUnusedArguments().Any());
				}
			}
		}

		[TestMethod]
		public void TestConfigValueTrackerReadsWithTargetArguments()
		{
			using SafeTestDirectory testRootDirectory = TestDirs.Create();
			using SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(Path.Combine(testRootDirectory.TemporaryDirectory, "Source"));
			using SafeTestFile testTargetTestFile = new(File.ReadAllText(Path.Combine(TestDirs.Stubs.FullName, "TargetStubs", "TestStub.Target.ubttest")), "TestStub.Target.cs", testSourceDirectory.TemporaryDirectory);
			using SafeTestFile testUprojectTestFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory);
			FileReference testUproject = new(testUprojectTestFile.TemporaryFile);
			DirectoryReference configDirectory = DirectoryReference.Combine(testUproject.Directory, "Config");
			FileReference engineIni = FileReference.Combine(configDirectory, "DefaultEngine.ini");
			DirectoryReference.CreateDirectory(configDirectory);
			File.WriteAllText(engineIni.FullName, "[S]\nK=1\nJ=1\n");
			ConfigCache.InvalidateCaches();
			RulesAssembly generatedTestRulesAssembly = RulesCompiler.CreateTargetRulesAssembly(testUproject, "TestStub", false, false, false, null, false, new TestLogger());

			ReadOnlyTargetRules rules = new(generatedTestRulesAssembly.CreateTargetRules("TestStub", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, new CommandLineArguments(["-ini:Engine:[S]:K=9"]), new TestLogger()));
			Assert.IsTrue(rules.ConfigValueTracker.TryGetValues(ConfigHierarchyType.Engine, testUproject.Directory, UnrealTargetPlatform.Win64, "S", "K", out IReadOnlyList<string>? overriddenValues));
			Assert.AreEqual("9", String.Join(",", overriddenValues));
			Assert.IsTrue(rules.ConfigValueTracker.TryGetValues(ConfigHierarchyType.Engine, testUproject.Directory, UnrealTargetPlatform.Win64, "S", "J", out IReadOnlyList<string>? fileValues));
			Assert.AreEqual("1", String.Join(",", fileValues));
			Assert.IsTrue(rules.ConfigValueTracker.IsValid(), "unchanged");

			File.WriteAllText(engineIni.FullName, "[S]\nK=5\nJ=1\n");
			ConfigCache.InvalidateCaches();
			Assert.IsTrue(rules.ConfigValueTracker.IsValid(), "after an edit of the key the target's -ini: argument overrides");

			File.WriteAllText(engineIni.FullName, "[S]\nK=5\nJ=2\n");
			ConfigCache.InvalidateCaches();
			Assert.IsFalse(rules.ConfigValueTracker.IsValid(), "after an edit of a key the target's arguments do not override");
		}
	}
}