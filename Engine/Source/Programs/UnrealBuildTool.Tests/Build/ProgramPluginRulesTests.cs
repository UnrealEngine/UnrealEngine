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
public class ProgramPluginRulesTests
{
	private static FileReference WritePlugin(DirectoryReference pluginDirectory, string fileName, string descriptorJson, params string[] moduleNames)
	{
		DirectoryReference.CreateDirectory(pluginDirectory);
		FileReference pluginFile = FileReference.Combine(pluginDirectory, fileName);
		File.WriteAllText(pluginFile.FullName, descriptorJson);
		foreach (string moduleName in moduleNames)
		{
			DirectoryReference moduleDirectory = DirectoryReference.Combine(pluginDirectory, "Source", moduleName);
			DirectoryReference.CreateDirectory(moduleDirectory);
			File.WriteAllText(FileReference.Combine(moduleDirectory, $"{moduleName}.Build.cs").FullName, $"using UnrealBuildTool;\n\npublic class {moduleName} : ModuleRules\n{{\n\tpublic {moduleName}(ReadOnlyTargetRules target) : base(target)\n\t{{\n\t}}\n}}\n");
		}
		return pluginFile;
	}

	private static RulesAssembly CreateEnginePluginAssembly(RulesAssembly parent, FileReference pluginFile)
	{
		return new RulesAssembly(new RulesScope("TestEnginePlugin", parent._scope), [pluginFile.Directory], [new PluginInfo(pluginFile, PluginType.Engine)], new Dictionary<FileReference, ModuleRulesContext>(), [], FileReference.Combine(pluginFile.Directory, "TestEnginePlugin.dll"), true, null, true, true, false, parent, new TestLogger());
	}

	[TestMethod]
	public void TestProgramEnabledPluginsReadWithTargetArguments()
	{
		using SafeTestDirectory testRootDirectory = TestDirs.Create();
		DirectoryReference sourceDirectory = DirectoryReference.Combine(new DirectoryReference(testRootDirectory.TemporaryDirectory), "Source");
		DirectoryReference.CreateDirectory(sourceDirectory);
		File.WriteAllText(FileReference.Combine(sourceDirectory, "TestStubProgram.Target.cs").FullName, File.ReadAllText(Path.Combine(TestDirs.Stubs.FullName, "TargetStubs", "TestStubProgram.Target.ubttest")));
		using SafeTestFile stubUprojectTestFile = TestDirs.CreateUniqueUproject(testRootDirectory.TemporaryDirectory);
		FileReference stubUproject = new(stubUprojectTestFile.TemporaryFile);
		FileReference pluginFile = WritePlugin(DirectoryReference.Combine(stubUproject.Directory, "EnginePlugins", "TestStubProgramConfigPlugin"), "TestStubProgramConfigPlugin.uplugin", "{\"FileVersion\": 3, \"SupportedPrograms\": [\"TestStubProgram\"]}");
		RulesAssembly rulesAssembly = CreateEnginePluginAssembly(RulesCompiler.CreateTargetRulesAssembly(stubUproject, "TestStubProgram", false, false, false, null, false, new TestLogger()), pluginFile);

		TargetRules rules = rulesAssembly.CreateTargetRules("TestStubProgram", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, null, null, new CommandLineArguments(["-ini:Engine:[Plugins]:+ProgramEnabledPlugins=TestStubProgramConfigPlugin"]), new TestLogger());
		UEBuildTarget target = new(new TargetDescriptor(null, rules.Name, rules.Platform, rules.Configuration, new UnrealArchitectures(UnrealArch.X64), null), new ReadOnlyTargetRules(rules), rulesAssembly);
		target.SetupPlugins(new TestLogger());

		Assert.IsNotNull(target.BuildPlugins);
		Assert.IsTrue(target.BuildPlugins.Any(x => x.Name == "TestStubProgramConfigPlugin"), $"built: [{String.Join(",", target.BuildPlugins.Select(x => x.Name))}]");
	}
}
