// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using System;
using System.Linq;
using UnrealBuildBase;
using UnrealBuildTool;

namespace Gauntlet
{
	/*
	 	public class RunUnreal<SourceType, OptionType> : BuildCommand
		where SourceType : UnrealBuildSource,
		where OptionType : UnrealTestOptions
	 */

	/// <summary>
	/// Base class for executing Unreal tests.
	/// For a full list of options see UnrealTestContextOption
	/// </summary>
	[Help("Run Unreal tests using Gauntlet")]
	[ParamHelp("Tests", "List of gauntlet tests to run", Required = true, MultiSelectSeparator = ",")]
	[ParamHelp("ExecCmds", "List commands to execute. NOTE: To provide ExecCmds to specific roles, use -EditorExecCmds, -ClientExecCmds, etc.", MultiSelectSeparator = "+")]
	[ParamHelp("Build", "Reference to the build that is being tested")]
	[ParamHelp("Configuration", "Configuration to perform tests on", Choices = new string[] { "Debug", "DebugGame", "Development", "Test", "Shipping"})]
	[ParamHelp("Platform", "Platforms to perform tests on and their params")]
	[ParamHelp("Packaged", "Run packaged build instead of staged", ParamType = typeof(bool))]
	[ParamHelp("Dev", "Run in Dev mode", ParamType = typeof(bool))]
	[ParamHelp("p4", "Enable p4v support", ParamType = typeof(bool))]
	[ParamHelp("MaxDuration", "Maximum duration for test in sections", ParamType = typeof(int), DefaultValue = 3600)]
	[ParamHelp("NoTimeout", "No maximum timeout", ParamType = typeof(bool))]
	[ParamHelp("TestIterations", "Number of iterations to repeat this test", ParamType = typeof(int), DefaultValue = 1)]
	[ParamHelp("CookedEditor", "Restricts usage of uncooked editor role", ParamType = typeof(bool))]
	[ParamHelp("CookedEditorFlavor", "Specifies RequiredFlavor for the cooked editor role", ParamType = typeof(string))]
	[ParamHelp("Devices", "List of devices to use for tests using the syntax: <platform>:<address>,<platform>:<address>,...", Action = ParamHelpAttribute.ParamAction.Append)]
	[ParamHelp("DeviceName", "Device name to constrain reservation", Action = ParamHelpAttribute.ParamAction.Append)]
	[ParamHelp("PrefSpec", "Device perfomance specification to constrain reservation (Minimum,Recommended,High)", Action = ParamHelpAttribute.ParamAction.Append)]
	[ParamHelp("PrefModel", "Device model to constrain reservation", Action = ParamHelpAttribute.ParamAction.Append)]
	[ParamHelp("NumClients", "Number of clients to run test with", ParamType = typeof(int), DefaultValue = 1)]
	[ParamHelp("Server", "Run test with server", ParamType = typeof(bool))]
	[ParamHelp("NullRHI", "Null Rendering Hardware Interface (run headless)", ParamType = typeof(bool))]
	[ParamHelp("Windowed", "Run in Windowed mode", ParamType = typeof(bool))]
	[ParamHelp("ResX", "Horizontal resolution", ParamType = typeof(int), DefaultValue = 1920)]
	[ParamHelp("ResY", "Vertical resolution", ParamType = typeof(int), DefaultValue = 1080)]
	[ParamHelp("Unattended", "Run in Unattended mode", ParamType = typeof(bool))]
	[ParamHelp("Reboot", "Reboot device before starting test", ParamType = typeof(bool))]
	[ParamHelp("SkipDeploy", "Skip deployment of build packages to devices", ParamType = typeof(bool))]
	[ParamHelp("Log", "Output Logs", ParamType = typeof(bool))]
	[ParamHelp("LogDir", "Location to store log files. Defaults to TempDir/Logs")]
	[ParamHelp("Timestamp", "Print timestamp prefix to Log lines", ParamType = typeof(bool))]
	[ParamHelp("TempDir", "Location to store temporary files. Defaults to GauntletTemp")]
	[ParamHelp("Verbose", "Verbose logging", ParamType = typeof(bool))]
	[ParamHelp("VeryVerbose", "Very Verbose logging", ParamType = typeof(bool))]
	[ParamHelp("HeartbeatPeriod", "Gauntlet heartbeat period", ParamType = typeof(float))]
	[ParamHelp("Args", "Extra arguments to pass to all role(s)")]
	[ParamHelp("ClientArgs", "Extra arguments passed to client role(s)")]
	[ParamHelp("ServerArgs", "Extra arguments passed to server role(s)")]
	[ParamHelp("EditorArgs", "Extra arguments passed to editor role(s)")]
	[ParamHelp("CookedEditorArgs", "Extra arguments passed to cooked editor role(s)")]
	[ParamHelp("EditorGameArgs", "Extra arguments passed to editor(s) when acting in the game role")]
	[ParamHelp("EditorServerArgs", "Extra arguments passed to editor(s) when acting in the server role")]
	[ParamHelp("Namespaces", "Comma-separated list of namespaces to check for tests.", MultiSelectSeparator = ",")]
	[ParamHelp("AdditionalArgs", "Any additional arguments to pass directly to the Gauntlet command line", IsArgument = true)]
	public class RunUnreal : BuildCommand
	{
		/// <summary>
		/// Test node to create if none were specified
		/// </summary>
		public virtual string DefaultTestName { get { return UnrealTestRunner.DefaultTestName; } }

		/// <summary>
		/// Main UAT entrance point. Custom games can derive from RunUnrealTests to run custom setup steps or
		/// directly set params on ContextOptions to remove the need for certain command line params (e.g.
		/// -project=FooGame
		/// </summary>
		/// <returns></returns>
		public override ExitCode Execute()
		{
			UnrealTestOptions ContextOptions = UnrealTestRunner.ParseOptions(Params, ToString().Split(".").Last());

			return RunTests(ContextOptions);
		}

		/// <summary>
		/// Execute all tests according to the provided context. To run tests from C# without this command, use
		/// UnrealTestRunner.Run.
		/// </summary>
		/// <param name="ContextOptions"></param>
		/// <returns></returns>
		public virtual ExitCode RunTests(UnrealTestOptions ContextOptions)
		{
			return UnrealTestRunner.RunTests(ContextOptions, Params, ToString(), new CommandHooks(this));
		}

		/// <summary>
		/// Setup the account pool for tests that use it. Internally our derived classes (e.g.
		/// RunOrionTests) fill these with the usernames and passwords for all of our various
		/// test accounts. This is left here as an example.
		/// </summary>
		/// <returns></returns>
		protected virtual void SetupAccounts()
		{
			UnrealTestRunner.SetupDefaultAccounts();
		}

		/// <summary>
		/// TearDown the account pool that was SetUp for tests.
		/// </summary>
		/// <returns></returns>
		protected virtual void TeardownAccounts()
		{
			UnrealTestRunner.TeardownDefaultAccounts();
		}

		protected void SetupDevices(UnrealTargetPlatform DefaultPlatform, UnrealTestOptions Options)
		{
			UnrealTestRunner.SetupDevices(DefaultPlatform, Options);
		}

		protected void SetupPlatformConfigurationProfiles(UnrealTargetPlatform PlatformType, UnrealTestOptions Options)
		{
			UnrealTestRunner.SetupPlatformConfigurationProfiles(PlatformType, Options);
		}

		/// <summary>
		/// The run's hooks: this command's virtual members.
		/// </summary>
		sealed class CommandHooks : UnrealTestRunHooks
		{
			readonly RunUnreal Command;

			public CommandHooks(RunUnreal InCommand)
			{
				Command = InCommand;
			}

			public override string DefaultTestName => Command.DefaultTestName;

			public override void SetupAccounts()
			{
				Command.SetupAccounts();
			}

			public override void TeardownAccounts()
			{
				Command.TeardownAccounts();
			}
		}
	}
}
