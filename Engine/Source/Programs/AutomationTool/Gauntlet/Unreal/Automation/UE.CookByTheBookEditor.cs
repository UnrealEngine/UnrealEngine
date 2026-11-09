// Copyright Epic Games, Inc. All Rights Reserved.

using Gauntlet;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnrealBuildTool;

namespace UE
{
	/// <summary>
	/// Implements the functionality of testing the cooking process in the editor
	/// </summary>
	public class CookByTheBookEditor : UnrealTestNode<UnrealTestConfiguration>
	{
		private const string CookingIsStartedKey = "The cooking process is started";		
		private const string CookingStartedPattern = "CookSettings for Memory";
		private const string CookingInProgressPattern = @"Cooked\s+packages\s+\d+\s+Packages\s+Remain\s+\d+\s+Total\s+\d+";
		private const string CookingCompletePattern = "Cook by the book total time in tick";
		// The channels the cooker and its package writers log to. Errors from other systems are out of scope; other tests cover them
		private static readonly string[] CookErrorChannels =
		[
			"LogCook",
			"LogCookCommandlet",
			"LogCookGenerationHelper",
			"LogCookList",
			"LogCookStats",
			"LogCookStatus",
			"LogSavePackage",
			"LogZenStoreWriter",
			"LogAssetRegistryGenerator"
		];
		// Ensures log to LogOutputDevice at Error or Warning level (GEnsuresAreErrors); an ensure while cooking is a cooker bug, so fail on it too
		private const string EnsurePattern = "Ensure condition failed";
		private string[] CookErrors;
		private ICookedContentProvider ContentProvider;

		protected const string CookingCompleteKey = "The cooking process is complete";
		protected const string CookingInProgressKey = "The cooking process is in progress";
		protected const string CookingContentIsPlacedCorrectlyKey = "The cooking content is placed correctly";
		protected string BaseEditorCommandLine = " -run=cook -log";
		protected UnrealLogStreamParser EditorLogParser;
		protected Checker Checker;
		protected CookRunConfig[] CookRuns;

		protected virtual CookRunConfig CurrentCookRun => CookRuns.FirstOrDefault();

		public CookByTheBookEditor(UnrealTestContext InContext) : base(InContext)
		{
			CookRuns = [new CookRunConfig()];
			CleanContentDir();
		}

		public override bool StartTest(int Pass, int InNumPasses)
		{
			bool IsStarted = base.StartTest(Pass, InNumPasses);

			InitTest();

			return IsStarted;
		}

		public override UnrealTestConfiguration GetConfiguration()
		{
			UnrealTestConfiguration Config = base.GetConfiguration();

			Config.AllRolesExit = true;

			if (CurrentCookRun is null)
			{
				ReportError("An editor role must be configured");
				CompleteTest(TestResult.Failed);
				return Config;
			}

			SetEditorRole(Config, false, CurrentCookRun);

			return Config;
		}

		public override void TickTest()
		{
			EditorLogParser.ReadStream();

			CookErrors = FindCookErrors();

			if (CookErrors.Any())
			{
				ReportError("There are cook errors. Ending test");
				CompleteTest(TestResult.Failed);
			}
			else if (Checker.PerformValidations() && CookHelpers.HaveAllInstancesExited(UnrealApp))
			{
				ReportInfo("The cooking process was successful, the cooking content is correct. Ending test");
				CompleteTest(TestResult.Passed);
			}

			base.TickTest();
		}

		protected virtual void InitTest()
		{
			CookErrors = [];

			Checker = new Checker();
			Checker.AddValidation(CookingIsStartedKey, IsCookingStarted);
			Checker.AddValidation(CookingInProgressKey, IsCookingInProgress);
			Checker.AddValidation(CookingCompleteKey, IsCookingComplete);
			Checker.AddValidation(CookingContentIsPlacedCorrectlyKey, IsCookedContentPlacedCorrectly);

			InitEditorLogStreamParser();
			SetupContentProvider();
		}

		protected override UnrealProcessResult GetExitCodeAndReason(StopReason InReason, UnrealLog InLog, UnrealRoleArtifacts InArtifacts,
			out string ExitReason, out int ExitCode)
		{
			if (InArtifacts.SessionRole.RoleType == UnrealTargetRole.Editor)
			{
				InLog.EngineInitializedPattern = CookingStartedPattern;
			}

			string ErrorDescription = GetExitReason();

			if (!string.IsNullOrEmpty(ErrorDescription))
			{
				ExitCode = -1;
				ExitReason = ErrorDescription;
				return UnrealProcessResult.TestFailure;
			}

			return base.GetExitCodeAndReason(InReason, InLog, InArtifacts, out ExitReason, out ExitCode);
		}

		protected void SetEditorRole(UnrealTestConfiguration Config, bool IsDeferred, CookRunConfig RunConfig)
		{
			string TargetPlatformName = GetTargetPlatformName();
			string ZenStoreArg = RunConfig.IsZenStoreUsed ? "-zenstore" : "-skipzenstore";
			string IncrementalCookArg = RunConfig.IsIncrementalCook ? " -cookincremental" : "";
			UnrealTestRole EditorRole = CookHelpers.AddRequiredRole(Config, UnrealTargetRole.Editor);
			EditorRole.CommandLine += $@" {BaseEditorCommandLine} -targetplatform={TargetPlatformName} {ZenStoreArg} {IncrementalCookArg}";
			EditorRole.DeferredLaunch = IsDeferred;
		}

		private void SetupContentProvider()
		{
			ContentProviderConfig Config = new ContentProviderConfig
			{
				TargetPlatform = GetTargetPlatform(),
				TargetPlatformName = GetTargetPlatformName(),
				ProjectName = Context.Options.Project,
				IsZenStoreUsed = CurrentCookRun.IsZenStoreUsed
			};

			CookedContentProviderFactory ContentProviderFactory = new CookedContentProviderFactory(Config);
			ContentProvider = ContentProviderFactory.GetProvider();
		}

		private void InitEditorLogStreamParser()
		{
			if (CookHelpers.GetRunningInstance(UnrealApp, UnrealTargetRole.Editor) is not { } EditorApp)
			{
				return;
			}

			ILogStreamReader LogStreamReader = EditorApp.GetLogBufferReader();
			EditorLogParser = new UnrealLogStreamParser(LogStreamReader);
		}

		private bool IsCookingStarted()
		{
			return EditorLogParser.GetLogLinesContaining(CookingStartedPattern).Any();
		}

		private bool IsCookingInProgress()
		{
			return EditorLogParser.GetLogLinesMatchingPattern(CookingInProgressPattern).Any();
		}

		protected virtual bool IsCookingComplete()
		{
			return EditorLogParser.GetLogLinesContaining(CookingCompletePattern).Any();
		}

		protected virtual bool IsCookedContentPlacedCorrectly()
		{
			if (!Checker.HasValidated(CookingCompleteKey))
			{
				return false;
			}

			ContentFolder ActualCookedContent = GetActualCookedContent();
			ContentFolder ExpectedCookedContent = GetExpectedCookedContent();
			ContentFolderEqualityComparer Comparer = new ContentFolderEqualityComparer();
			bool IsCookedContentPlacedCorrectly = Comparer.Equals(ExpectedCookedContent, ActualCookedContent);

			ReportInfo(ActualCookedContent.ToString());

			if (!IsCookedContentPlacedCorrectly)
			{
				ReportError("The cooked content is not valid");
				CompleteTest(TestResult.Failed);
				return false;
			}

			// A Zen store cook keeps its packages in Zen, so only loose cooks are expected to fill these folders
			if (CurrentCookRun.IsZenStoreUsed)
			{
				ReportInfo("Skipping the check that the cooked content folders hold files: this cook writes its packages to the Zen store");
				return true;
			}

			string[] FoldersWithoutFiles = FindFoldersWithoutFiles(GetSavedCookedPlatformPath(), ExpectedCookedContent.SubFolders).ToArray();

			if (FoldersWithoutFiles.Any())
			{
				ReportError($"The cooked content folders hold no files: {string.Join(", ", FoldersWithoutFiles)}");
				CompleteTest(TestResult.Failed);
				return false;
			}

			return true;
		}

		private static IEnumerable<string> FindFoldersWithoutFiles(string ParentPath, IEnumerable<ContentFolder> ExpectedFolders)
		{
			foreach (ContentFolder ExpectedFolder in ExpectedFolders)
			{
				string FolderPath = Path.Combine(ParentPath, ExpectedFolder.Name);

				if (ExpectedFolder.SubFolders.Any())
				{
					foreach (string FolderWithoutFiles in FindFoldersWithoutFiles(FolderPath, ExpectedFolder.SubFolders))
					{
						yield return FolderWithoutFiles;
					}
				}
				else if (!Directory.EnumerateFiles(FolderPath, "*", SearchOption.AllDirectories).Any())
				{
					yield return FolderPath;
				}
			}
		}

		protected ContentFolder GetActualCookedContent()
		{
			string SavedCookedPlatformPath = GetSavedCookedPlatformPath();
			ContentFolder CookedContent = ContentFolderReader.ReadFolderStructure(SavedCookedPlatformPath, 1);

			return CookedContent;
		}

		protected virtual ContentFolder GetExpectedCookedContent()
		{
			ContentFolder CookedContent = ContentProvider.GetCookedContent();

			return CookedContent;
		}

		private string[] FindCookErrors()
		{
			// The commandlet's exit code is not checked, so errors in the cook channels and ensures must be caught here.
			// Only the editor's log is read, so the client launched after the cook can't fail the test this way.
			string[] CookErrors = EditorLogParser
				.GetEventsFromChannels(CookErrorChannels)
				.Where(E => E.Level == UnrealLog.LogLevel.Error)
				.Concat(EditorLogParser
					.GetEventsFromChannels(["LogOutputDevice"])
					.Where(E => E.Message.Contains(EnsurePattern)))
				.Select(E => E.ToString())
				.ToArray();

			return CookErrors;
		}

		protected void CleanContentDir()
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

			string[] FailedEvents = GetFailedValidations();

			if (FailedEvents.Any())
			{
				ErrorBuilder.Append($"The expected events in the logs have not occurred: {string.Join("\n", FailedEvents)}");
			}

			return ErrorBuilder.ToString();
		}

		private string[] GetFailedValidations()
		{
			return Checker.Validations.Values
				.Where(I => !I.IsValidated)
				.Select(I => I.ActionKey)
				.ToArray();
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

		protected string GetSavedCookedPlatformPath()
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

		protected void CompleteTest(TestResult TestResult)
		{
			MarkTestComplete();
			SetUnrealTestResult(TestResult);
		}

		protected class CookRunConfig
		{
			public bool IsZenStoreUsed { get; init; }
			public bool IsIncrementalCook { get; init; }
		}
	}
}
