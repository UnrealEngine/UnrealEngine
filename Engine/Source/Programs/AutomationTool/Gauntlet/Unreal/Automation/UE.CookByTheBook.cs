// Copyright Epic Games, Inc. All Rights Reserved.

using Gauntlet;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnrealBuildTool;
using static UE.CookOnTheFly;
using Log = Gauntlet.Log;

namespace UE
{
	public class CookByTheBook : UnrealTestNode<UnrealTestConfiguration>
	{
		private const string CookingCompleteKey = "The cooking process is complete";
		private const string CookingStartedPattern = "CookSettings for Memory";
		private const string CookingInProgressPattern = @"Cooked\s+packages\s+\d+\s+Packages\s+Remain\s+\d+\s+Total\s+\d+";
		private const string CookingCompletePattern = "Cook by the book total time in tick";
		private const string ClientStartedPattern = "Starting Game";

		private UnrealLogStreamParser EditorLogParser;
		private UnrealLogStreamParser ClientLogParser;
		private Checker Checker;
		private string[] CookErrors;

		protected string BaseEditorCommandLine = @" -run=cook -log -ini:Game:[/Script/UnrealEd.ProjectPackagingSettings]:bUseZenStore=false";

		public CookByTheBook(UnrealTestContext InContext) : base(InContext)
		{
			EditorLogParser = new UnrealLogStreamParser();
			ClientLogParser = new UnrealLogStreamParser();
			CookErrors = Array.Empty<string>();

			Checker = new Checker();
			Checker.Validate("The cooking process is started", IsCookingStarted);
			Checker.Validate("The cooking process is in progress", IsCookingInProgress);
			Checker.Validate(CookingCompleteKey, IsCookingComplete);
			Checker.Validate("The cooking content is placed correctly", IsCookedContentPlacedCorrectly);
			Checker.Validate("The client is started", IsClientStarted);

			CleanContentDir();
		}

		public override UnrealTestConfiguration GetConfiguration()
		{
			UnrealTestConfiguration Config = base.GetConfiguration();

			Config.AllRolesExit = true;

			SetEditorRole(Config);
			SetClientRole(Config);

			return Config;
		}

		public override void TickTest()
		{
			base.TickTest();

			ReadEditorLogStream();
			ReadClientLogStream();

			CookErrors = FindCookErrors();

			if (CookErrors.Any())
			{
				Log.Error("There are cook errors. Ending test");
				CompleteTest(TestResult.Failed);
			}

			if (Checker.CheckAll())
			{
				Log.Info("The cooking process was successful, the cooking content is correct, the client was launched. Ending test");
				CompleteTest(TestResult.Passed);
			}
		}

		protected override UnrealProcessResult GetExitCodeAndReason(StopReason InReason, UnrealLog InLog, UnrealRoleArtifacts InArtifacts,
			out string ExitReason, out int ExitCode)
		{
			InLog.EngineInitializedPattern = InArtifacts.SessionRole.RoleType switch
			{
				UnrealTargetRole.Editor => CookingStartedPattern,
				UnrealTargetRole.Client => ClientStartedPattern,
				_ => InLog.EngineInitializedPattern
			};

			string ErrorDescription = GetExitReason();

			if (!string.IsNullOrEmpty(ErrorDescription))
			{
				ExitCode = -1;
				ExitReason = ErrorDescription;
				return UnrealProcessResult.TestFailure;
			}

			return base.GetExitCodeAndReason(InReason, InLog, InArtifacts, out ExitReason, out ExitCode);
		}

		private void SetEditorRole(UnrealTestConfiguration Config)
		{
			UnrealTestRole EditorRole = Config.RequireRole(UnrealTargetRole.Editor);
			string TargetPlatformName = GetTargetPlatformName();

			EditorRole.CommandLine += $@" {BaseEditorCommandLine} -targetplatform={TargetPlatformName}";
		}

		private static void SetClientRole(UnrealTestConfiguration Config)
		{
			UnrealTestRole ClientRole = Config.RequireRole(UnrealTargetRole.Client);
			ClientRole.DeferredLaunch = true;

			ClientRole.CommandLine += " -log";
		}

		private void LaunchDeferredClient()
		{
			UnrealSessionInstance SessionInstance = TestSessions.GetValueOrDefault(Name)?.SessionInstance;
			UnrealSessionInstance.RoleInstance DeferredRole = SessionInstance?.DeferredRoles?.FirstOrDefault();

			if (DeferredRole is null || !SessionInstance.LaunchDeferredRole(DeferredRole.Role))
			{
				Log.Error("The client hasn't been started");
				CompleteTest(TestResult.Failed);
			}
		}

		private void ReadEditorLogStream()
		{
			if (TestInstance.EditorApp is null)
			{
				return;
			}

			EditorLogParser.ReadStream(TestInstance.EditorApp.GetLogBufferReader());
		}

		private void ReadClientLogStream()
		{
			IAppInstance ClientApp = TestInstance.ClientApps.FirstOrDefault();

			if (ClientApp is null)
			{
				return;
			}

			ClientLogParser.ReadStream(ClientApp.GetLogBufferReader());
		}

		private bool IsCookingStarted()
		{
			return EditorLogParser.GetLogLinesContaining(CookingStartedPattern).Any();
		}

		private bool IsCookingInProgress()
		{
			return EditorLogParser.GetLogLinesMatchingPattern(CookingInProgressPattern).Any();
		}

		private bool IsCookingComplete()
		{
			bool IsCookingComplete = EditorLogParser.GetLogLinesContaining(CookingCompletePattern).Any();

			if (IsCookingComplete)
			{
				LaunchDeferredClient();
			}

			return IsCookingComplete;
		}

		private bool IsCookedContentPlacedCorrectly()
		{
			if (!Checker.HasValidated(CookingCompleteKey))
			{
				return false;
			}

			ContentFolder ActualCookedContent = GetActualCookedContent();
			ContentFolder ExpectedCookedContent = GetExpectedCookedContent();
			ContentFolderEqualityComparer Comparer = new ContentFolderEqualityComparer();
			bool IsCookedContentPlacedCorrectly = Comparer.Equals(ExpectedCookedContent, ActualCookedContent);

			Log.Info(ActualCookedContent.ToString());

			if (!IsCookedContentPlacedCorrectly)
			{
				Log.Error("The cooked content is not valid");
				CompleteTest(TestResult.Failed);
			}

			return IsCookedContentPlacedCorrectly;
		}

		protected ContentFolder GetActualCookedContent()
		{
			string SavedCookedPlatformPath = GetSavedCookedPlatformPath();
			ContentFolder CookedContent = ContentFolderReader.ReadFolderStructure(SavedCookedPlatformPath, 1);

			return CookedContent;
		}

		protected virtual ContentFolder GetExpectedCookedContent()
		{
			List<string> EngineFiles = ["GlobalShaderCache-PCD3D_SM5.bin", "GlobalShaderCache-VULKAN_SM6.bin"];

			if (GetTargetPlatform() == UnrealTargetPlatform.Win64)
			{
				EngineFiles.Add("GlobalShaderCache-PCD3D_SM6.bin");
			}

			string TargetPlatformName = GetTargetPlatformName();
			ContentFolder CookedContent = new ContentFolder(TargetPlatformName)
			{
				SubFolders =
				[
					new ContentFolder("Engine")
					{
						SubFolders = new List<ContentFolder>
						{
							new("Content"),
							new("Plugins")
						},
						Files = EngineFiles.ToArray()
					},
					new ContentFolder(Context.Options.Project)
					{
						SubFolders = new List<ContentFolder>
						{
							new("Content"),
							new("Metadata"),
							new("Plugins")
						},
						Files = new List<string>{ "AssetRegistry.bin" }
					}
				]
			};

			return CookedContent;
		}

		private bool IsClientStarted()
		{
			return ClientLogParser.GetLogLinesContaining(ClientStartedPattern).Any();
		}

		private string[] FindCookErrors()
		{
			string[] CookErrors = EditorLogParser
				.GetEventsFromChannels(["LogCook"])
				.Where(E => E.Level == UnrealLog.LogLevel.Error)
				.Select(E => E.Message)
				.ToArray();

			return CookErrors;
		}

		private void CleanContentDir()
		{
			string SavedCookedPath = GetSavedCookedPath();

			if (!Directory.Exists(SavedCookedPath))
			{
				return;
			}

			Directory.Delete(SavedCookedPath, true);
		}

		private string GetExitReason()
		{
			StringBuilder ErrorBuilder = new StringBuilder();

			if (CookErrors.Any())
			{
				ErrorBuilder.Append($"There are cook errors: {string.Join("\n", CookErrors)}");
			}

			string[] FailedEvents = GetFailedEvents();

			if (FailedEvents.Any())
			{
				ErrorBuilder.Append($"The expected events in the logs have not occurred: {string.Join("\n", FailedEvents)}");
			}

			return ErrorBuilder.ToString();
		}

		private string[] GetFailedEvents()
		{
			string[] FailedEvents = Checker.GetValidations().Keys.ToArray();

			return FailedEvents;
		}

		protected string GetSavedPath()
		{
			string ProjectPath = GetProjectPath();
			string SavedPath = Path.Combine(ProjectPath, "Saved");

			return SavedPath;
		}

		protected string GetProjectPath()
		{
			string NormalizedProjectFilePath = Context.Options.ProjectPath.ToNormalizedPath();
			string ProjectPath = Path.GetDirectoryName(NormalizedProjectFilePath) ?? string.Empty;

			return ProjectPath;
		}

		private string GetSavedCookedPlatformPath()
		{
			string SavedCookedPath = GetSavedCookedPath();
			string TargetPlatformName = GetTargetPlatformName();
			string SavedCookedPlatformPath = Path.Combine(SavedCookedPath, TargetPlatformName);

			return SavedCookedPlatformPath;
		}

		private string GetSavedCookedPath()
		{
			string SavedPath = GetSavedPath();
			string SavedCookedPath = Path.Combine(SavedPath, "Cooked");

			return SavedCookedPath;
		}

		private UnrealTargetPlatform GetTargetPlatform()
		{
			UnrealTargetPlatform TargetPlatform = Context.GetRoleContext(UnrealTargetRole.Editor).Platform;

			return TargetPlatform;
		}

		protected string GetTargetPlatformName()
		{
			UnrealTargetPlatform TargetPlatform = GetTargetPlatform();
			string TargetPlatformName = UnrealHelpers.GetPlatformName(TargetPlatform, UnrealTargetRole.Editor, false);

			return TargetPlatformName;
		}

		private void CompleteTest(TestResult TestResult)
		{
			MarkTestComplete();
			SetUnrealTestResult(TestResult);
		}
	}
}