// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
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

		[TestMethod]
		public void TestWasmPrecompiledCoreRefusesAllocatorsItCannotLink()
		{
			Action<string, ModuleRules, ReadOnlyTargetRules>? throwIfCannotLink = GetWasmPlatformMethod<Action<string, ModuleRules, ReadOnlyTargetRules>>("ThrowIfPrecompiledCoreCannotLinkAllocator");
			if (throwIfCannotLink == null)
			{
				Assert.Inconclusive("This UnrealBuildTool has no Wasm platform extension");
				return;
			}

			RunOnStubEditorTargetRules(testTargetRules =>
			{
				// Set here: this machine's BuildConfiguration.xml applies to the rules
				testTargetRules.bOverrideBuildEnvironment = false;
				testTargetRules.bDisableLinking = false;
				testTargetRules.BuildEnvironment = TargetBuildEnvironment.Shared;
				ReadOnlyTargetRules target = new(testTargetRules);
				ModuleRules core = new(target) { bUsePrecompiled = true };

				// A precompiled Core calls emmalloc's memory statistics functions: dlmalloc lacks them, none links no malloc at all, and
				// Emscripten has no allocator by the third name (a misspelt emmalloc variant)
				(string Allocator, string Says)[] refused = [("dlmalloc", "-WasmMalloc=mimalloc"), ("none", "provide malloc and free"), ("emmalloc-memvalidat", "is not an allocator Emscripten has")];
				foreach ((string allocator, string says) in refused)
				{
					SetWasmSetting(testTargetRules, "Malloc", allocator);
					BuildLogEventException ex = Assert.ThrowsExactly<BuildLogEventException>(() => throwIfCannotLink("Core", core, target), $"Malloc = {allocator}");
					StringAssert.Contains(ex.Message, allocator, StringComparison.Ordinal);
					StringAssert.Contains(ex.Message, says, StringComparison.Ordinal);
				}

				// emmalloc and its variants define those functions, and mimalloc runs on emmalloc
				string[] linked = ["emmalloc", "emmalloc-memvalidate", "mimalloc"];
				foreach (string allocator in linked)
				{
					SetWasmSetting(testTargetRules, "Malloc", allocator);
					throwIfCannotLink("Core", core, target);
				}

				// Only a build that links the engine's precompiled Core: not another module, not a Core compiled by this build, not without
				// linking, and not in a unique build environment or for a program, whose precompiled Core is the target's own
				SetWasmSetting(testTargetRules, "Malloc", "dlmalloc");
				throwIfCannotLink("Engine", core, target);
				core.bUsePrecompiled = false;
				throwIfCannotLink("Core", core, target);
				core.bUsePrecompiled = true;
				testTargetRules.bDisableLinking = true;
				throwIfCannotLink("Core", core, target);
				testTargetRules.bDisableLinking = false;
				testTargetRules.BuildEnvironment = TargetBuildEnvironment.Unique;
				throwIfCannotLink("Core", core, target);
				testTargetRules.BuildEnvironment = TargetBuildEnvironment.Shared;
				testTargetRules.Type = TargetType.Program;
				throwIfCannotLink("Core", core, target);
				testTargetRules.Type = TargetType.Editor;

				// UBT's opt-out, for an engine whose Core was compiled for another allocator; a name Emscripten lacks never links
				testTargetRules.bOverrideBuildEnvironment = true;
				throwIfCannotLink("Core", core, target);
				SetWasmSetting(testTargetRules, "Malloc", "none");
				throwIfCannotLink("Core", core, target);
				SetWasmSetting(testTargetRules, "Malloc", "emmalloc-memvalidat");
				Assert.ThrowsExactly<BuildLogEventException>(() => throwIfCannotLink("Core", core, target));
			});
		}

		[TestMethod]
		public void TestWasmPrecompiledCoreWarnsAboutProjectOnlySettings()
		{
			Action<string, ModuleRules, ReadOnlyTargetRules, ILogger>? warnAboutSettings = GetWasmPlatformMethod<Action<string, ModuleRules, ReadOnlyTargetRules, ILogger>>("WarnAboutSettingsForPrecompiledCore");
			if (warnAboutSettings == null)
			{
				Assert.Inconclusive("This UnrealBuildTool has no Wasm platform extension");
				return;
			}

			RunOnStubEditorTargetRules(testTargetRules =>
			{
				// Set here: this machine's BuildConfiguration.xml applies to the rules
				testTargetRules.bAllowLTCG = false;
				testTargetRules.bOverrideBuildEnvironment = false;
				testTargetRules.BuildEnvironment = TargetBuildEnvironment.Shared;
				testTargetRules.bDisableLinking = false;
				ReadOnlyTargetRules target = new(testTargetRules);
				ModuleRules core = new(target) { bUsePrecompiled = true };
				CaptureLogger logger = new();

				// Default web settings: nothing
				warnAboutSettings("Core", core, target, logger);
				Assert.AreEqual(0, logger.Events.Count);

				// One warning for each setting the engine's precompiled modules were compiled without, for mimalloc, and for an allocator
				// that bOverrideBuildEnvironment lets through
				void ExpectOneWarning(string says)
				{
					logger.Events.Clear();
					warnAboutSettings("Core", core, target, logger);
					Assert.AreEqual(1, logger.Events.Count, says);
					Assert.AreEqual(LogLevel.Warning, logger.Events[0].Level, says);
					Assert.AreEqual(KnownLogEvents.Validation, logger.Events[0].Id, says);
					StringAssert.Contains(logger.Events[0].ToString(), says, StringComparison.Ordinal);
				}

				SetWasmSetting(testTargetRules, "bHonorSizeOptimization", true);
				ExpectOneWarning("-WasmSizeOpt (WasmPlatform.bHonorSizeOptimization)");
				SetWasmSetting(testTargetRules, "bHonorSizeOptimization", false);
				SetWasmSetting(testTargetRules, "LTO", "thin");
				ExpectOneWarning("-WASMLTO=thin (WasmPlatform.LTO)");
				SetWasmSetting(testTargetRules, "LTO", String.Empty);
				testTargetRules.bAllowLTCG = true;
				ExpectOneWarning("-LTCG");
				testTargetRules.bAllowLTCG = false;
				SetWasmSetting(testTargetRules, "Malloc", "mimalloc");
				ExpectOneWarning("The allocator mimalloc ");
				testTargetRules.bOverrideBuildEnvironment = true;
				SetWasmSetting(testTargetRules, "Malloc", "dlmalloc");
				ExpectOneWarning("bOverrideBuildEnvironment lets");
				SetWasmSetting(testTargetRules, "Malloc", "none");
				ExpectOneWarning("the game provides malloc and free");

				// Only for a build that links the engine's precompiled Core: not another module, not a Core compiled by this build, not
				// without linking, and not in a unique build environment or for a program
				SetWasmSetting(testTargetRules, "bHonorSizeOptimization", true);
				logger.Events.Clear();
				warnAboutSettings("Engine", core, target, logger);
				testTargetRules.bDisableLinking = true;
				warnAboutSettings("Core", core, target, logger);
				testTargetRules.bDisableLinking = false;
				testTargetRules.BuildEnvironment = TargetBuildEnvironment.Unique;
				warnAboutSettings("Core", core, target, logger);
				testTargetRules.BuildEnvironment = TargetBuildEnvironment.Shared;
				testTargetRules.Type = TargetType.Program;
				warnAboutSettings("Core", core, target, logger);
				testTargetRules.Type = TargetType.Editor;
				core.bUsePrecompiled = false;
				warnAboutSettings("Core", core, target, logger);
				Assert.AreEqual(0, logger.Events.Count);
			});
		}

		/// <summary>
		/// A static method of the Wasm platform, found by name so this project builds without the Wasm platform extension
		/// </summary>
		/// <typeparam name="TDelegate">The method's signature</typeparam>
		/// <param name="name">Name of the method, such as "ThrowIfPrecompiledCoreCannotLinkAllocator"</param>
		/// <returns>The method, or null when this UnrealBuildTool has no Wasm platform extension</returns>
		static TDelegate? GetWasmPlatformMethod<TDelegate>(string name) where TDelegate : Delegate
		{
			if (typeof(TargetRules).Assembly.GetType("UnrealBuildTool.WasmPlatform") is not Type wasmPlatformType)
			{
				return null;
			}
			MethodInfo method = wasmPlatformType.GetMethod(name, BindingFlags.NonPublic | BindingFlags.Static) ?? throw new InvalidOperationException($"WasmPlatform has no static method {name}");
			return method.CreateDelegate<TDelegate>();
		}

		/// <summary>
		/// Sets one of a target's web settings (TargetRules.WasmPlatform), found by name as the Wasm platform is
		/// </summary>
		/// <param name="rules">The target's rules</param>
		/// <param name="name">Name of the WasmTargetRules field, such as "Malloc"</param>
		/// <param name="value">The value to set</param>
		static void SetWasmSetting(TargetRules rules, string name, object value)
		{
			object settings = typeof(TargetRules).GetProperty("WasmPlatform")?.GetValue(rules) ?? throw new InvalidOperationException("TargetRules has no WasmPlatform");
			FieldInfo field = settings.GetType().GetField(name) ?? throw new InvalidOperationException($"WasmTargetRules has no {name}");
			field.SetValue(settings, value);
		}

		/// <summary>
		/// Runs a test on the rules of the test stubs' Win64 editor target, made for a temporary project
		/// </summary>
		/// <param name="test">The test, given the rules</param>
		static void RunOnStubEditorTargetRules(Action<TargetRules> test)
		{
			using (SafeTestDirectory testRootDirectory = TestDirs.Create())
			using (SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(Path.Combine(testRootDirectory.TemporaryDirectory, "Source")))
			using (SafeTestFile testEditorTargetTestFile = new(File.ReadAllText(Path.Combine(TestDirs.Stubs.FullName, "TargetStubs", "TestStubEditor.Target.ubttest")), "TestStubEditor.Target.cs", testSourceDirectory.TemporaryDirectory))
			using (SafeTestFile testUprojectTestFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory))
			{
				FileReference testUproject = new(testUprojectTestFile.TemporaryFile);
				RulesAssembly generatedTestRulesAssembly = RulesCompiler.CreateTargetRulesAssembly(testUproject, "TestStubEditor", false, false, false, null, false, new TestLogger());
				test(generatedTestRulesAssembly.CreateTargetRules("TestStubEditor", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, null, new TestLogger()));
			}
		}
	}
}