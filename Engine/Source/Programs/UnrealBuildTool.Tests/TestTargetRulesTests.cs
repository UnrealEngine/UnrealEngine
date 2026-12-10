// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

[TestClass]
public class TestTargetRulesTests
{
	/// <summary>
	/// Creating a test target that compiles against the engine must not change the flags of other test targets.
	/// </summary>
	[TestMethod]
	public void TestCompileAgainstFlagsArePerTarget()
	{
		DirectoryReference testStubsDirectory = TestDirs.Stubs;

		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		using SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(Path.Combine(testRootDirectory.TemporaryDirectory, "Source"));
		using SafeTestFile testTargetTestFile = new(File.ReadAllText(Path.Combine(testStubsDirectory.FullName, "TargetStubs", "TestStubTests.Target.ubttest")), "TestStubTests.Target.cs", testSourceDirectory.TemporaryDirectory);
		using SafeTestFile engineTestTargetTestFile = new(File.ReadAllText(Path.Combine(testStubsDirectory.FullName, "TargetStubs", "TestStubEngineTests.Target.ubttest")), "TestStubEngineTests.Target.cs", testSourceDirectory.TemporaryDirectory);
		using SafeTestFile testUprojectTestFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory);

		FileReference testUproject = new(testUprojectTestFile.TemporaryFile);
		RulesAssembly generatedTestRulesAssembly = RulesCompiler.CreateTargetRulesAssembly(testUproject, "TestStubTests", false, false, false, null, false, new TestLogger());

		TargetRules engineTestTargetRules = generatedTestRulesAssembly.CreateTargetRules("TestStubEngineTests", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, null, new TestLogger());
		TargetRules testTargetRules = generatedTestRulesAssembly.CreateTargetRules("TestStubTests", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, null, new TestLogger());

		Assert.IsTrue(engineTestTargetRules.bCompileAgainstEngine);
		Assert.IsTrue(engineTestTargetRules.bCompileAgainstCoreUObject);
		Assert.IsFalse(testTargetRules.bCompileAgainstEngine);
		Assert.IsFalse(testTargetRules.bCompileAgainstCoreUObject);
	}

	/// <summary>
	/// TestMode turns the flags on with these arguments when it finds the modules in the dependency graph.
	/// </summary>
	[TestMethod]
	public void TestCompileAgainstFlagsAreConfigurable()
	{
		DirectoryReference testStubsDirectory = TestDirs.Stubs;

		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		using SafeTestDirectory testSourceDirectory = SafeTestDirectory.CreateTestDirectory(Path.Combine(testRootDirectory.TemporaryDirectory, "Source"));
		using SafeTestFile testTargetTestFile = new(File.ReadAllText(Path.Combine(testStubsDirectory.FullName, "TargetStubs", "TestStubTests.Target.ubttest")), "TestStubTests.Target.cs", testSourceDirectory.TemporaryDirectory);
		using SafeTestFile testUprojectTestFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory);

		FileReference testUproject = new(testUprojectTestFile.TemporaryFile);
		RulesAssembly generatedTestRulesAssembly = RulesCompiler.CreateTargetRulesAssembly(testUproject, "TestStubTests", false, false, false, null, false, new TestLogger());

		CommandLineArguments arguments = new(["-CompileAgainstEngine", "-CompileAgainstApplicationCore", "-CompileAgainstCoreUObject", "-CompileAgainstEditor"]);
		TargetRules testTargetRules = generatedTestRulesAssembly.CreateTargetRules("TestStubTests", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, testUproject, arguments, new TestLogger());

		Assert.IsTrue(testTargetRules.bCompileAgainstEngine);
		Assert.IsTrue(testTargetRules.bCompileAgainstApplicationCore);
		Assert.IsTrue(testTargetRules.bCompileAgainstCoreUObject);
		Assert.IsTrue(testTargetRules.bCompileAgainstEditor);
		Assert.IsEmpty(arguments.GetUnusedArguments());
	}
}
