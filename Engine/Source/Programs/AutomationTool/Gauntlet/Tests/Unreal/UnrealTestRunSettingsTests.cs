// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.Unreal
{
	[TestClass]
	public sealed class UnrealTestRunSettingsTests
	{
		/// <summary>
		/// The arguments DevStreams.xml's "Incremental Run EngineTest Harmonix Tests Win64" node gives RunUnreal.
		/// </summary>
		const string HarmonixCommandLine = "-project=\"EngineTest/EngineTest.uproject\" -build=Editor -test=\"UE.EditorAutomation\" -RunTest=\"Group:HarmonixEngine\" -unattended -maxduration=7200 -verbose -RHIValidation -RHI=d3d11 -ResumeOnCriticalFailure";

		static UnrealTestRunSettings HarmonixSettings() => new UnrealTestRunSettings
		{
			Project = "EngineTest/EngineTest.uproject",
			Build = "Editor",
			Tests = new[] { "UE.EditorAutomation" },
			MaxDuration = 7200,
			Unattended = true,
			Verbose = true,
			TestArguments = new[] { "RunTest=Group:HarmonixEngine", "RHIValidation", "RHI=d3d11", "ResumeOnCriticalFailure" },
		};

		/// <summary>
		/// The arguments UAT gives a command for a command line: split as the OS does, without the leading dash.
		/// </summary>
		static string[] CommandArguments(string CommandLine)
		{
			return CommandLineArguments.Split(CommandLine).Select(Argument => Argument.Substring(1)).ToArray();
		}

		static UnrealTestRunSettings Minimal(IReadOnlyList<string>? TestArguments = null) => new UnrealTestRunSettings
		{
			Project = "EngineTest",
			Build = "Editor",
			Tests = new[] { "UE.EditorAutomation" },
			TestArguments = TestArguments ?? Array.Empty<string>(),
		};

		[TestMethod]
		public void Harmonix_GivesTheArgumentsOfTheXmlCommand()
		{
			IReadOnlyList<string> Arguments = HarmonixSettings().ToArguments();

			CollectionAssert.AreEquivalent(CommandArguments(HarmonixCommandLine), Arguments.ToArray());
		}

		[TestMethod]
		public void Harmonix_ParsesAsTheXmlCommandDoes()
		{
			Params Typed = new Params(HarmonixSettings().ToArguments());
			Params Xml = new Params(CommandArguments(HarmonixCommandLine));

			foreach (string Name in new[] { "project", "build", "test", "RunTest", "maxduration", "RHI" })
			{
				Assert.AreEqual(Xml.ParseValue(Name, null), Typed.ParseValue(Name, null), Name);
			}
			foreach (string Name in new[] { "unattended", "verbose", "RHIValidation", "ResumeOnCriticalFailure" })
			{
				Assert.IsTrue(Typed.ParseParam(Name), Name);
			}
			Assert.AreEqual("Group:HarmonixEngine", Typed.ParseValue("RunTest", null));
		}

		[TestMethod]
		public void ToArguments_PutsTypedSettingsFirstThenTestArgumentsInOrder()
		{
			UnrealTestRunSettings Settings = new UnrealTestRunSettings
			{
				Project = "Lyra",
				Build = @"P:\Builds\Lyra\1234",
				Tests = new[] { "UE.BootTest", "UE.Networking(Param=1)" },
				Platform = UnrealTargetPlatform.Win64,
				Configuration = UnrealTargetConfiguration.Test,
				MaxDuration = 600,
				Unattended = true,
				Verbose = true,
				VeryVerbose = true,
				NullRHI = true,
				TestArguments = new[] { "B=2", "A" },
			};

			CollectionAssert.AreEqual(new[]
			{
				"project=Lyra",
				@"build=P:\Builds\Lyra\1234",
				"test=UE.BootTest",
				"test=UE.Networking(Param=1)",
				"platform=Win64",
				"configuration=Test",
				"maxduration=600",
				"unattended",
				"verbose",
				"veryverbose",
				"nullrhi",
				"B=2",
				"A",
			}, Settings.ToArguments().ToArray());
		}

		[TestMethod]
		public void ToArguments_LeavesOutUnsetSettings()
		{
			CollectionAssert.AreEqual(new[] { "project=EngineTest", "build=Editor", "test=UE.EditorAutomation" }, Minimal().ToArguments().ToArray());
		}

		[TestMethod]
		public void ToArguments_EachTestIsOneTestArgument()
		{
			Params Parsed = new Params(new UnrealTestRunSettings
			{
				Project = "EngineTest",
				Build = "Editor",
				Tests = new[] { "UE.A", "UE.B" },
			}.ToArguments());

			CollectionAssert.AreEqual(new[] { "UE.A", "UE.B" }, Parsed.ParseValues("test=").ToArray());
		}

		[TestMethod]
		public void ToArguments_StripsTheLeadingDashOfTestArgumentsAndKeepsSpaces()
		{
			IReadOnlyList<string> Arguments = Minimal(new[] { "-ExecCmds=Automation RunTests Foo", " -NoSound " }).ToArguments();

			CollectionAssert.AreEqual(new[] { "ExecCmds=Automation RunTests Foo", "NoSound" }, Arguments.Skip(3).ToArray());
			Assert.AreEqual("Automation RunTests Foo", new Params(Arguments).ParseValue("ExecCmds", null));
		}

		[TestMethod]
		public void ToArguments_LeavesDashesInsideTestArguments()
		{
			IReadOnlyList<string> Arguments = Minimal(new[] { "EditorArgs=-NoShaderCompile -dpcvars=r.Foo=1" }).ToArguments();

			Assert.AreEqual("EditorArgs=-NoShaderCompile -dpcvars=r.Foo=1", Arguments.Last());
		}

		[TestMethod]
		[DataRow("-project=Other")]
		[DataRow("Build=Other")]
		[DataRow("builds=Other")]
		[DataRow("test=Other")]
		[DataRow("Tests=Other")]
		[DataRow("platform=Linux")]
		[DataRow("configuration=Shipping")]
		[DataRow("MaxDuration=1")]
		[DataRow("-unattended")]
		[DataRow("Verbose")]
		[DataRow("veryverbose")]
		[DataRow("NullRHI")]
		[DataRow("--project=Other")]
		[DataRow("Gauntlet.Verbose")]
		[DataRow("-Gauntlet.VeryVerbose")]
		public void ToArguments_RefusesTestArgumentsThatSetATypedSetting(string TestArgument)
		{
			Assert.ThrowsExactly<ArgumentException>(() => Minimal(new[] { TestArgument }).ToArguments());
		}

		[TestMethod]
		public void ToArguments_AllowsTestArgumentsThatOnlyStartLikeATypedSetting()
		{
			IReadOnlyList<string> Arguments = Minimal(new[] { "BuildMachine", "TestIterations=2", "ProjectPath=Foo" }).ToArguments();

			CollectionAssert.AreEqual(new[] { "BuildMachine", "TestIterations=2", "ProjectPath=Foo" }, Arguments.Skip(3).ToArray());
		}

		[TestMethod]
		[DataRow("")]
		[DataRow(" ")]
		[DataRow("-")]
		[DataRow("=Value")]
		public void ToArguments_RefusesEmptyTestArguments(string TestArgument)
		{
			Assert.ThrowsExactly<ArgumentException>(() => Minimal(new[] { TestArgument }).ToArguments());
		}

		[TestMethod]
		public void ToArguments_RefusesMissingSettings()
		{
			Assert.ThrowsExactly<ArgumentException>(() => new UnrealTestRunSettings { Project = "", Build = "Editor", Tests = new[] { "UE.A" } }.ToArguments());
			Assert.ThrowsExactly<ArgumentException>(() => new UnrealTestRunSettings { Project = "EngineTest", Build = " ", Tests = new[] { "UE.A" } }.ToArguments());
			Assert.ThrowsExactly<ArgumentException>(() => new UnrealTestRunSettings { Project = "EngineTest", Build = "Editor", Tests = Array.Empty<string>() }.ToArguments());
			Assert.ThrowsExactly<ArgumentException>(() => new UnrealTestRunSettings { Project = "EngineTest", Build = "Editor", Tests = new[] { "" } }.ToArguments());
			Assert.ThrowsExactly<ArgumentException>(() => new UnrealTestRunSettings { Project = "EngineTest", Build = "Editor", Tests = new[] { " , ," } }.ToArguments());
		}

		[TestMethod]
		[DataRow(0)]
		[DataRow(-1)]
		public void ToArguments_RefusesANonPositiveMaxDuration(int MaxDuration)
		{
			Assert.ThrowsExactly<ArgumentException>(() => new UnrealTestRunSettings { Project = "EngineTest", Build = "Editor", Tests = new[] { "UE.A" }, MaxDuration = MaxDuration }.ToArguments());
		}

		[TestMethod]
		public void Run_PutsBackTheGlobalsAndLogLevelWhenTheRunThrows()
		{
			string ProjectDirectory = System.IO.Path.Combine(System.IO.Path.GetTempPath(), $"UnrealTestRunnerTests-{Guid.NewGuid():N}");
			System.IO.Directory.CreateDirectory(ProjectDirectory);
			string ProjectFile = System.IO.Path.Combine(ProjectDirectory, "RunnerTest.uproject");
			System.IO.File.WriteAllText(ProjectFile, "{}");

			Params PreviousParams = Globals.Params;
			string PreviousBuildCommand = Globals.BuildCommand;
			LogLevel PreviousLogLevel = Log.Level;
			try
			{
				Log.Level = LogLevel.Normal;
				UnrealTestRunSettings Settings = new UnrealTestRunSettings
				{
					Project = ProjectFile,
					Build = "Editor",
					Tests = new[] { "UE.EditorAutomation" },
					VeryVerbose = true,
					// RunTests raises the log level, then throws on -forcestepfail before it looks for a build.
					TestArguments = new[] { "forcestepfail" },
				};

				Assert.ThrowsExactly<AutomationTool.AutomationException>(() => UnrealTestRunner.Run(Settings));

				Assert.AreEqual(LogLevel.Normal, Log.Level);
				Assert.AreSame(PreviousParams, Globals.Params);
				Assert.AreEqual(PreviousBuildCommand, Globals.BuildCommand);
			}
			finally
			{
				Globals.Params = PreviousParams;
				Globals.BuildCommand = PreviousBuildCommand;
				Log.Level = PreviousLogLevel;
				System.IO.Directory.Delete(ProjectDirectory, true);
			}
		}

		[TestMethod]
		public void DefaultHooks_UseRunUnrealsDefaultTest()
		{
			Assert.AreEqual("DefaultTest", new UnrealTestRunHooks().DefaultTestName);
			Assert.AreEqual(UnrealTestRunner.DefaultTestName, new RunUnreal().DefaultTestName);
		}
	}
}
