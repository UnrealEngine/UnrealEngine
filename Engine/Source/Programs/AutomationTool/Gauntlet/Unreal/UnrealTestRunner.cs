// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using AutomationTool.DeviceReservation;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnrealBuildBase;
using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// What a run of Unreal tests lets its caller customize: the test to run when none is named, and how test accounts are
	/// set up and torn down. RunUnreal and the commands derived from it customize it through their virtual members.
	/// </summary>
	public class UnrealTestRunHooks
	{
		/// <summary>
		/// The test to run if none was named.
		/// </summary>
		public virtual string DefaultTestName => UnrealTestRunner.DefaultTestName;

		/// <summary>
		/// Sets up the account pool before the tests are created.
		/// </summary>
		public virtual void SetupAccounts()
		{
			UnrealTestRunner.SetupDefaultAccounts();
		}

		/// <summary>
		/// Tears down the account pool after the tests ran.
		/// </summary>
		public virtual void TeardownAccounts()
		{
			UnrealTestRunner.TeardownDefaultAccounts();
		}
	}

	/// <summary>
	/// Runs Unreal tests through Gauntlet: the work of the RunUnreal command, without constructing it.
	/// Start a run from C# with Run(UnrealTestRunSettings); RunUnreal and the commands derived from it are adapters over
	/// ParseOptions and RunTests.
	/// </summary>
	public static class UnrealTestRunner
	{
		/// <summary>
		/// The command name a run started from C# reports itself as, as RunUnreal does.
		/// </summary>
		public const string CommandName = "RunUnreal";

		/// <summary>
		/// The test RunUnreal runs if none was named.
		/// </summary>
		public const string DefaultTestName = "DefaultTest";

		/// <summary>
		/// The namespaces RunUnreal looks for tests in.
		/// </summary>
		public const string DefaultNamespaces = "Gauntlet.UnrealTest,UnrealGame,UnrealEditor";

		/// <summary>
		/// Environment variable that can be set to trigger the cleanup of Options.TempDir upon completion
		/// </summary>
		const string CleanEnvironmentVariable = "UE_GauntletCleanTempDir";

		static ILogger Logger => CommandUtils.Logger;

		/// <summary>
		/// Runs the tests of typed settings, as RunUnreal run with their arguments would. Gauntlet's global parameters,
		/// command name and log level are the run's while it runs, and are put back afterwards, whether it passed, failed
		/// or threw.
		/// </summary>
		/// <param name="Settings">What to test, and how.</param>
		/// <param name="Hooks">The default test and the account setup. Null: RunUnreal's.</param>
		/// <returns>Success if every test passed, else Error_TestFailure. A caller that must fail on a failed test throws.</returns>
		public static ExitCode Run(UnrealTestRunSettings Settings, UnrealTestRunHooks Hooks = null)
		{
			ArgumentNullException.ThrowIfNull(Settings);

			string[] Arguments = Settings.ToArguments().ToArray();

			Params PreviousParams = Globals.Params;
			string PreviousBuildCommand = Globals.BuildCommand;
			LogLevel PreviousLogLevel = Log.Level;
			try
			{
				UnrealTestOptions Options = ParseOptions(Arguments, CommandName);
				return RunTests(Options, Arguments, CommandName, Hooks ?? new UnrealTestRunHooks());
			}
			finally
			{
				Globals.Params = PreviousParams;
				Globals.BuildCommand = PreviousBuildCommand;
				Log.Level = PreviousLogLevel;
			}
		}

		/// <summary>
		/// Makes the arguments Gauntlet's global parameters and parses RunUnreal's options from them.
		/// </summary>
		/// <param name="Arguments">The command's arguments, without leading dashes, as UAT passes them to a command.</param>
		/// <param name="BuildCommandName">The name of the command the run reports itself as.</param>
		/// <exception cref="AutomationException">No project was given.</exception>
		public static UnrealTestOptions ParseOptions(IReadOnlyList<string> Arguments, string BuildCommandName)
		{
			Globals.Params = new Params(Arguments);
			Globals.BuildCommand = BuildCommandName;

			UnrealTestOptions ContextOptions = new UnrealTestOptions();

			AutoParam.ApplyParamsAndDefaults(ContextOptions, Globals.Params.AllArguments);

			if (string.IsNullOrEmpty(ContextOptions.Project))
			{
				throw new AutomationException("No project specified. Use -project=ShooterGame etc");
			}

			ContextOptions.Namespaces = DefaultNamespaces;
			ContextOptions.UsesSharedBuildType = true;

			return ContextOptions;
		}

		/// <summary>
		/// Executes all tests according to the provided options, then writes the Horde step and job summaries.
		/// Gauntlet's global parameters must hold the arguments (see ParseOptions).
		/// </summary>
		/// <param name="ContextOptions">The parsed options.</param>
		/// <param name="Arguments">The command's arguments, without leading dashes: read for -forcestepfail, -log and -clean.</param>
		/// <param name="ExecutorName">The name of the command that launched the run, for the test executor.</param>
		/// <param name="Hooks">The default test and the account setup.</param>
		/// <returns>Success if every test passed, else Error_TestFailure.</returns>
		public static ExitCode RunTests(UnrealTestOptions ContextOptions, IReadOnlyList<string> Arguments, string ExecutorName, UnrealTestRunHooks Hooks)
		{
			string[] CommandArguments = Arguments.ToArray();

			if (ContextOptions.Verbose)
			{
				Gauntlet.Log.Level = Gauntlet.LogLevel.Verbose;
			}

			if (ContextOptions.VeryVerbose)
			{
				Gauntlet.Log.Level = Gauntlet.LogLevel.VeryVerbose;
			}

			// Use this flag if iterating in horde to get a test immediately declared invalid.
			if (CommandUtils.ParseParam(CommandArguments, "forcestepfail"))
			{
				string ErrorMessage = "-forcestepfail specified on commandline.";
				Horde.ReportInvalidatingIssue(Horde.GauntletHordeStepMessage.TestStepMessage, ErrorMessage);
				throw new AutomationException(ErrorMessage);
			}
			if (CommandUtils.ParseParam(CommandArguments, "log"))
			{
				if (!Directory.Exists(ContextOptions.LogDir))
				{
					Directory.CreateDirectory(ContextOptions.LogDir);
				}

				// include test names and timestamp in log filename as multiple (parallel or sequential) Gauntlet tests may be outputting to same directory
				string LogPath = Path.Combine(ContextOptions.LogDir, string.Format("GauntletLog{0}-{1}.txt", ContextOptions.TestList.Aggregate(new StringBuilder(), (SB, T) => SB.AppendFormat("-{0}", T.ToString())).ToString(), DateTime.Now.ToString(@"yyyy.MM.dd.HH.mm.ss")));
				Gauntlet.Log.Verbose("Writing Gauntlet log to {0}", LogPath);
				Gauntlet.Log.SaveToFile(LogPath);
			}

			// prune our temp folder
			Utils.SystemHelpers.CleanupMarkedDirectories(ContextOptions.TempDir, 7);

			if (string.IsNullOrEmpty(ContextOptions.Build))
			{
				string ErrorMessage = "No build specified. Use -build=p:\\path\\to\\build";
				Horde.ReportInvalidatingIssue(Horde.GauntletHordeStepMessage.BuildNotSpecified, ErrorMessage);
				throw new AutomationException(ErrorMessage);
			}

			if (typeof(UnrealBuildSource).IsAssignableFrom(ContextOptions.BuildSourceType) == false)
			{
				string ErrorMessage = "Provided BuildSource type does not inherit from UnrealBuildSource";
				Horde.ReportInvalidatingIssue(Horde.GauntletHordeStepMessage.InvalidBuildSource, ErrorMessage);
				throw new AutomationException(ErrorMessage);
			}

			// make -test=none implicit if no test is supplied

			if (ContextOptions.TestList.Count == 0)
			{
				Gauntlet.Log.Info("No test specified, using default '{0}'", Hooks.DefaultTestName);
				ContextOptions.TestList.Add(TestRequest.CreateRequest(Hooks.DefaultTestName));
			}

			bool EditorForAllRoles = Globals.Params.ParseParam("editor") || string.Equals(ContextOptions.Build, "editor", StringComparison.OrdinalIgnoreCase);

			if (EditorForAllRoles)
			{
				Gauntlet.Log.Verbose("Will use Editor for all roles");
			}

			Dictionary<UnrealTargetRole, UnrealTestRoleContext> RoleContexts = new Dictionary<UnrealTargetRole, UnrealTestRoleContext>();

			// Default platform to the current os
			UnrealTargetPlatform DefaultPlatform = BuildHostPlatform.Current.Platform;
			UnrealTargetConfiguration DefaultConfiguration = UnrealTargetConfiguration.Development;

			DirectoryReference UnrealPath = new DirectoryReference(!string.IsNullOrEmpty(ContextOptions.EditorDir) ? ContextOptions.EditorDir : Environment.CurrentDirectory);

			// todo, pass this in as a BuildSource and remove the ContextOption params specific to finding builds
			UnrealBuildSource BuildInfo = (UnrealBuildSource)Activator.CreateInstance(ContextOptions.BuildSourceType, new object[] { ContextOptions.Project, ContextOptions.ProjectPath, UnrealPath, ContextOptions.UsesSharedBuildType, ContextOptions.Build, ContextOptions.SearchPaths });

			// Tag the the job with metadata about the build 
			Horde.AddJobBuildMetaData(BuildInfo);

			// Setup accounts
			Hooks.SetupAccounts();

			List<ITestNode> AllTestNodes = new List<ITestNode>();

			bool InitializedDevices = false;

			// for all platforms we want to test...
			foreach (ArgumentWithParams PlatformWithParams in ContextOptions.PlatformList)
			{
				string PlatformString = PlatformWithParams.Argument;

				// combine global and platform-specific params
				Params CombinedParams = new Params(ContextOptions.Params.AllArguments.Concat(PlatformWithParams.AllArguments).ToArray());

				UnrealTargetPlatform PlatformType = UnrealTargetPlatform.Parse(PlatformString);

				SetupPlatformConfigurationProfiles(PlatformType, ContextOptions);

				if (!InitializedDevices)
				{
					// Setup the devices and assign them to the executor
					SetupDevices(PlatformType, ContextOptions);
					InitializedDevices = true;
				}

				//  Create a context for each process type to operate as
				foreach (UnrealTargetRole Type in Enum.GetValues(typeof(UnrealTargetRole)))
				{
					UnrealTestRoleContext Role = new UnrealTestRoleContext();

					// Default to these
					Role.Type = Type;
					Role.Platform = DefaultPlatform;
					Role.Configuration = DefaultConfiguration;

					// globally, what was requested (e.g -platform=Win64 -configuration=Shipping)
					UnrealTargetPlatform RequestedPlatform = PlatformType;
					UnrealTargetConfiguration RequestedConfiguration = ContextOptions.Configuration;

					// look for FooConfiguration, FooPlatform overrides.
					// e.g. ServerConfiguration, ServerPlatform
					string PlatformRoleString = Globals.Params.ParseValue(Type.ToString() + "Platform", null);
					string ConfigString = Globals.Params.ParseValue(Type.ToString() + "Configuration", null);

					if (string.IsNullOrEmpty(PlatformRoleString) == false)
					{
						RequestedPlatform = UnrealTargetPlatform.Parse(PlatformRoleString);
						ContextOptions.RolePlatformOverrides[Type] = RequestedPlatform;
					}

					if (string.IsNullOrEmpty(ConfigString) == false)
					{
						RequestedConfiguration = (UnrealTargetConfiguration)Enum.Parse(typeof(UnrealTargetConfiguration), ConfigString, true);
					}

					// look for-args= and then -clientargs= and -editorargs etc
					List<string> ArgsParams = Globals.Params.ParseValues("Args", false /* bCommaSeparated */);
					List<string> RoleArgsParams = Globals.Params.ParseValues(Type.ToString() + "Args", false /* bCommaSeparated */);
					ArgsParams.AddRange(RoleArgsParams);
					Role.ExtraArgs = string.Join(' ', ArgsParams);

					// look for -clientexeccmds=, -editorexeccmds= etc, these are separate from clientargs for sanity
					string ExecCmds = Globals.Params.ParseValue("ExecCmds", "");
					string RoleExecCmds = Globals.Params.ParseValue(Type.ToString() + "ExecCmds", "");
					if (!string.IsNullOrEmpty(ExecCmds))
					{
						Role.ExtraArgs += string.Format(" -ExecCmds=\"{0}\"", ExecCmds);
					}

					if (!string.IsNullOrEmpty(RoleExecCmds))
					{
						Role.ExtraArgs += string.Format(" -ExecCmds=\"{0}\"", RoleExecCmds);
					}

					bool UsesEditor = EditorForAllRoles || Globals.Params.ParseParam("Editor" + Type.ToString());

					if (UsesEditor)
					{
						Gauntlet.Log.Verbose("Will use Editor for role {0}", Type);
					}

					Role.Skip = Globals.Params.ParseParam("Skip" + Type.ToString());

					if (Role.Skip)
					{
						Gauntlet.Log.Verbose("Will use NullPlatform to skip role {0}", Type);
					}

					// TODO - the below is a bit rigid, but maybe that's good enough since the "actually use the editor.." option
					// is specific to clients and servers

					bool bPlatformOverride = ContextOptions.RolePlatformOverrides.ContainsKey(Type);
					if (bPlatformOverride)
					{
						Role.Platform = ContextOptions.RolePlatformOverrides[Type];
					}

					if (Type.IsClient())
					{
						if (!bPlatformOverride)
						{
							Role.Platform = RequestedPlatform;
						}
						Role.Configuration = RequestedConfiguration;

						if (UsesEditor)
						{
							Role.Type = UnrealTargetRole.EditorGame;
							Role.Platform = DefaultPlatform;
							if (Role.Configuration > UnrealTargetConfiguration.Development)
							{
								Role.Configuration = UnrealTargetConfiguration.Development;
							}
						}
					}
					else if (Type.IsServer())
					{
						Role.Configuration = RequestedConfiguration;

						if (UsesEditor)
						{
							Role.Type = UnrealTargetRole.EditorServer;
							Role.Platform = DefaultPlatform;
							if (Role.Configuration > UnrealTargetConfiguration.Development)
							{
								Role.Configuration = UnrealTargetConfiguration.Development;
							}
						}
					}
					else if (Type.IsEditor())
					{
						Role.Configuration = RequestedConfiguration;
						if (Role.Configuration > UnrealTargetConfiguration.Development)
						{
							Role.Configuration = UnrealTargetConfiguration.Development;
						}
					}

					Gauntlet.Log.Verbose("Mapped Role {0} to RoleContext {1}", Type, Role);

					RoleContexts[Type] = Role;
				}

				UnrealTestContext Context = new UnrealTestContext(BuildInfo, RoleContexts, ContextOptions);

				IEnumerable<ITestNode> TestNodes = CreateTestList(Context, CombinedParams, PlatformWithParams);

				AllTestNodes.AddRange(TestNodes);
			}

			bool AllTestsPassed = ExecuteTests(ContextOptions, AllTestNodes, CommandArguments, ExecutorName);

			// Tear down accounts
			Hooks.TeardownAccounts();

			// Generate Horde summary for CIS test
			Horde.GenerateStepSummary();
			Horde.GenerateJobSummary();

			return AllTestsPassed ? ExitCode.Success : ExitCode.Error_TestFailure;
		}

		static bool ExecuteTests(UnrealTestOptions Options, IEnumerable<ITestNode> TestList, string[] CommandArguments, string ExecutorName)
		{
			// Create the test executor
			var Executor = new TestExecutor(ExecutorName);

			try
			{
				bool Result = Executor.ExecuteTests(Options, TestList);

				return Result;
			}
			catch (System.Exception ex)
			{
				Gauntlet.Log.Info("");
				Gauntlet.Log.Error("{0}.\r\n\r\n{1}", ex.Message, ex.StackTrace);

				return false;
			}
			finally
			{
				Executor.Dispose();

				DevicePool.Instance.Dispose();

				foreach (ITestNode Node in TestList)
				{
					if (Node is IDisposable DisposableNode)
					{
						DisposableNode.Dispose();
					}
				}

				bool bCleanFromArgument = CommandUtils.ParseParam(CommandArguments, "Clean");
				bool bCleanFromEnvironmentVariable = bool.TryParse(Environment.GetEnvironmentVariable(CleanEnvironmentVariable), out bool bCleanEnvvar) && bCleanEnvvar;
				bool bCleanFromEnvvarAllowed = !DevicePool.DeviceReservationBlock || DevicePool.DeviceReservationBlockFinalStep;
				if (bCleanFromArgument || (bCleanFromEnvironmentVariable && bCleanFromEnvvarAllowed))
				{
					// Flush any undisposed file streams that may be holding onto tempdir files
					GC.Collect();
					GC.WaitForPendingFinalizers();

					Logger.LogInformation("Cleaning TempDir '{GauntletTempDir}' by request...", Options.TempDir);
					CommandUtils.DeleteDirectory(Options.TempDir);
				}

				GC.Collect();
			}
		}

		/// <summary>
		/// Create the list of tests specified by the context. 
		/// </summary>
		static IEnumerable<ITestNode> CreateTestList(UnrealTestContext Context, Params DefaultParams, ArgumentWithParams PlatformParams = null)
		{
			List<ITestNode> NodeList = new List<ITestNode>();

			IEnumerable<string> Namespaces = Context.Options.Namespaces.Split(',').Select(S => S.Trim());

			UnrealTargetPlatform UnrealPlatform = UnrealTargetPlatform.Parse(PlatformParams.Argument);

			// Create an instance of each test and add it to the executor
			foreach (var Test in Context.Options.TestList)
			{
				// create a copy of the context for this test
				UnrealTestContext TestContext = (UnrealTestContext)Context.Clone();

				// if test specifies platforms, filter for this context
				if (Test.Platforms.Count() > 0 && Test.Platforms.Where(Plat => Plat.Argument == PlatformParams.Argument).Count() == 0)
				{
					continue;
				}

				if (Denylist.Instance.IsTestDenylisted(Test.TestName, UnrealPlatform, TestContext.BuildInfo.Branch))
				{
					Gauntlet.Log.Info("Test {0} is currently denylisted on {1} in branch {2}", Test.TestName, UnrealPlatform, TestContext.BuildInfo.Branch);
					continue;
				}

				// combine global and test-specific params
				Params CombinedParams = new Params(DefaultParams.AllArguments.Concat(Test.TestParams.AllArguments).ToArray());

				// parse any target constraints
				List<string> PerfSpecArgs = CombinedParams.ParseValues("PerfSpec", false);
				string PerfSpecArg = PerfSpecArgs.Count > 0 ? PerfSpecArgs.Last() : "Unspecified";
				EPerfSpec PerfSpec;
				if (!Enum.TryParse<EPerfSpec>(PerfSpecArg, true, out PerfSpec))
				{
					string ErrorMessage = string.Format("Unable to convert perfspec '{0}' into an EPerfSpec", PerfSpec);
					Horde.ReportInvalidatingIssue(Horde.GauntletHordeStepMessage.InvalidPerfSpec, ErrorMessage);
					throw new AutomationException(ErrorMessage);
				}

				// parse hardware model
				List<string> ModelArgs = CombinedParams.ParseValues("PerfModel", false);
				string Model = ModelArgs.Count > 0 ? ModelArgs.Last() : string.Empty;

				List<string> DeviceNameArgs = Globals.Params.ParseValues("DeviceName", false);
				string DeviceName = DeviceNameArgs.Count > 0 ? DeviceNameArgs.Last() : string.Empty;

				Reservation.Tags DeviceTags = new Reservation.Tags();
				DeviceTags.AddTags(Globals.Params.ParseValues("RequiredDeviceTags", true), Reservation.Tags.Type.Required);
				DeviceTags.AddTags(Globals.Params.ParseValues("PreferredDeviceTags", true), Reservation.Tags.Type.Preferred);
				DeviceTags.AddTags(Globals.Params.ParseValues("UndesiredDeviceTags", true), Reservation.Tags.Type.Undesired);
				DeviceTags.AddTags(Globals.Params.ParseValues("BlockedDeviceTags", true), Reservation.Tags.Type.Blocked);

				TestContext.Constraint = new UnrealDeviceTargetConstraint(UnrealPlatform, PerfSpec, Model, DeviceName, DeviceTags);

				// parse worker job id
				List<string> WorkerJobIDArgs = CombinedParams.ParseValues("WorkerJobID", false);
				TestContext.WorkerJobID = WorkerJobIDArgs.Count > 0 ? WorkerJobIDArgs.Last() : null;

				TestContext.TestParams = CombinedParams;

				// This will throw if the test cannot be created
				ITestNode NewTest = Utils.TestConstructor.ConstructTest<ITestNode, UnrealTestContext>(Test.TestName, TestContext, Namespaces);

				if (CombinedParams.ParseParam("listargs") || CombinedParams.ParseParam("listallargs"))
				{
					NewTest.DisplayCommandlineHelp();
				}
				else
				{
					NodeList.Add(NewTest);
				}
			}

			return NodeList;
		}

		/// <summary>
		/// Sets up the account pool as RunUnreal does: with the account of -username= and -password=, if both are given.
		/// </summary>
		public static void SetupDefaultAccounts()
		{
			// Set up account manager before we set up accounts.
			AccountPool.Initialize();

			string Username = Globals.Params.ParseValue("username", null);
			string Password = Globals.Params.ParseValue("password", null);

			if (!string.IsNullOrEmpty(Username) && !string.IsNullOrEmpty(Password))
			{
				AccountPool.Instance.RegisterAccount(new EpicAccount(Username, Password));
			}
		}

		/// <summary>
		/// Tears down the account pool that SetupDefaultAccounts set up.
		/// </summary>
		public static void TeardownDefaultAccounts()
		{
			AccountPool.Shutdown();
		}

		/// <summary>
		/// Adds the devices of the options to the device pool: local and virtual devices, and those of -devices=.
		/// </summary>
		public static void SetupDevices(UnrealTargetPlatform DefaultPlatform, UnrealTestOptions Options)
		{
			Reservation.ReservationDetails = Options.JobDetails;

			DevicePool.Instance.SetLocalOptions(Options.TempDir, Options.Parallel > 1, Options.DeviceURL);
			DevicePool.Instance.AddLocalDevices(Options.MaxLocalDevices);
			DevicePool.Instance.AddVirtualDevices(Options.MaxVirtualDevices);

			foreach (var DeviceWithParams in Options.DeviceList)
			{
				UnrealTargetPlatform Platform = DefaultPlatform;

				// see if one of the params is a platform
				foreach (var Param in DeviceWithParams.AllArguments)
				{
					if (UnrealTargetPlatform.TryParse(Param, out Platform))
					{
						break;
					}
				}

				DevicePool.Instance.AddDevices(Platform, DeviceWithParams.Argument);
			}
		}

		/// <summary>
		/// Discovers the engine's and the project's device configuration profiles for a platform.
		/// </summary>
		public static void SetupPlatformConfigurationProfiles(UnrealTargetPlatform PlatformType, UnrealTestOptions Options)
		{
			string EngineDeviceConfigDir = Path.Combine(Globals.UnrealRootDir, "Engine", "Build", "DeviceConfigProfiles");
			string ProjectDeviceConfigDir = Path.Combine(Options.ProjectPath.Directory.FullName, "Build", "DeviceConfigProfiles");

			DeviceConfigurationCache.Instance.DiscoverConfigurationProfiles(PlatformType, "Engine", EngineDeviceConfigDir);
			DeviceConfigurationCache.Instance.DiscoverConfigurationProfiles(PlatformType, Options.Project, ProjectDeviceConfigDir);
		}
	}
}
