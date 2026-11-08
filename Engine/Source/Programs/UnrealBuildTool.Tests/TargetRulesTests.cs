// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests
{
	[TestClass]
	public class TargetRulesTests
	{
		[TestMethod]
		public void TestNoStaticDestructorsClangVersion()
		{
			// -fc++-static-destructors=thread-local is in the first LLVM 20 release; 20.0.x are main-branch snapshots
			Assert.IsFalse(UEBuildTarget.SupportsNoStaticDestructors(null));
			Assert.IsFalse(UEBuildTarget.SupportsNoStaticDestructors(new System.Version(19, 1, 7)));
			Assert.IsFalse(UEBuildTarget.SupportsNoStaticDestructors(new System.Version(20, 0, 9)));
			Assert.IsTrue(UEBuildTarget.SupportsNoStaticDestructors(new System.Version(20, 1, 0)));
			Assert.IsTrue(UEBuildTarget.SupportsNoStaticDestructors(new System.Version(23, 1, 4)));
		}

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

		[TestMethod]
		public void TestTargetRequiresUniqueEnvironmentWasmPlatform()
		{
			// Found by name, so this project builds without the Wasm platform extension
			if (typeof(TargetRules).GetProperty("WasmPlatform") is not PropertyInfo wasmPlatformProperty)
			{
				Assert.Inconclusive("This UnrealBuildTool has no Wasm platform extension");
				return;
			}

			// The web settings that change how engine modules compile, and only those
			HashSet<string> expectedUnique = ["bWasm64", "Malloc", "bSimd128", "bSseEmulation", "bHonorSizeOptimization", "LTO", "ExtraCompileArgs"];

			DirectoryReference testStubsDirectory = TestDirs.Stubs;

			using (SafeTestDirectory testRootDirectory = TestDirs.Create())
			using (SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(Path.Combine(testRootDirectory.TemporaryDirectory, "Source")))
			using (SafeTestFile testEditorTargetTestFile = new(File.ReadAllText(Path.Combine(testStubsDirectory.FullName, "TargetStubs", "TestStubEditor.Target.ubttest")), "TestStubEditor.Target.cs", testSourceDirectory.TemporaryDirectory))
			using (SafeTestFile testUprojectTestFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory))
			{
				FileReference testUproject = new(testUprojectTestFile.TemporaryFile);
				RulesAssembly generatedTestRulesAssembly = RulesCompiler.CreateTargetRulesAssembly(testUproject, "TestStubEditor", false, false, false, null, false, new TestLogger());
				// A Win64 editor target: UBT compares the web settings for every target in a shared build environment
				TargetRules testTargetRules = generatedTestRulesAssembly.CreateTargetRules("TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, null, new TestLogger());
				object wasmPlatform = wasmPlatformProperty.GetValue(testTargetRules) ?? throw new InvalidOperationException("TargetRules.WasmPlatform is null");
				FieldInfo[] fields = wasmPlatform.GetType().GetFields(BindingFlags.Public | BindingFlags.Instance);

				Assert.IsTrue(fields.Where(x => x.GetCustomAttribute<RequiresUniqueBuildEnvironmentAttribute>() != null).Select(x => x.Name).ToHashSet().SetEquals(expectedUnique));

				foreach (FieldInfo field in fields)
				{
					object? value = field.GetValue(wasmPlatform);
					field.SetValue(wasmPlatform, ChangedValue(value));
					Dictionary<string, (string?, string?)> changedProperties = [];
					bool result = testTargetRules.RequiresUniqueEnvironment(generatedTestRulesAssembly, null, changedProperties, out _);
					field.SetValue(wasmPlatform, value);

					Assert.AreEqual(expectedUnique.Contains(field.Name), result, field.Name);
					Assert.AreEqual(expectedUnique.Contains(field.Name), changedProperties.ContainsKey(field.Name), field.Name);
				}
			}
		}

		/// <summary>
		/// A different value of the same type: a bool negated, an int plus one, a string with a suffix
		/// </summary>
		/// <param name="value">The current value</param>
		/// <returns>The different value</returns>
		static object ChangedValue(object? value) => value switch
		{
			bool flag => !flag,
			int number => number + 1,
			string text => text + "-changed",
			null => throw new InvalidOperationException("No changed value for null"),
			_ => throw new InvalidOperationException($"No changed value for {value.GetType().Name}"),
		};
	}
}