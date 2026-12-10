// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Gauntlet;
using System.Linq;
using System.Text.RegularExpressions;

namespace UE
{
	/// <summary>
	/// Implements the functionality of testing the cooking process with the possibility of restarting the cooking in a new editor
	/// </summary>
	public class CookByTheBookEditors : CookByTheBookEditor
	{
		// The cook summary line, e.g. "Packages Cooked: 3891, Packages Incrementally Skipped: 0, Packages Skipped by Platform: 232, Total Packages: 4123".
		// The cooker leaves out the skipped count when the package writer decides what is skipped (diff and validate modes).
		private const string PackageStatisticsPattern = @"Packages Cooked:\s*(?<Cooked>\d+),(?:\s*Packages Incrementally Skipped:\s*(?<Skipped>\d+),)?";

		protected int CookRunIndex;

		protected override CookRunConfig CurrentCookRun => CookRuns.ElementAtOrDefault(CookRunIndex);

		public CookByTheBookEditors(UnrealTestContext InContext) : base(InContext)
		{
			// Do nothing
		}

		public override void CleanupTest()
		{
			CookRunIndex = 0;
			base.CleanupTest();
		}

		public override UnrealTestConfiguration GetConfiguration()
		{
			UnrealTestConfiguration Config = base.GetConfiguration();

			foreach (CookRunConfig RunConfig in CookRuns.Skip(1))
			{
				SetEditorRole(Config, true, RunConfig);
			}

			return Config;
		}

		protected void RestartEditorRole()
		{
			if (CookRunIndex >= CookRuns.Length - 1)
			{
				ReportError("No more editor runs available");
				CompleteTest(TestResult.Failed);
				return;
			}

			ReportInfo("Restart the editor");

			StopRunningRoles();
			MarkTestStarted(); // to prevent the test from being marked as completed and continue to run

			if (!CookHelpers.TryLaunchDeferredRole(UnrealApp.SessionInstance, UnrealTargetRole.Editor))
			{
				ReportError($"Couldn't launch the deferred role {UnrealTargetRole.Editor}");
				CompleteTest(TestResult.Failed);
				return;
			}

			CookRunIndex++;
			InitTest();
		}

		/// <summary>
		/// Reads the cooked and incrementally skipped package counts from the current editor's cook summary line.
		/// Returns null until the line is logged, or if the cooked count can't be read; the caller's validation then
		/// never passes and the test fails under that validation's name. Skipped is null if the cooker left the count
		/// out or it can't be read.
		/// </summary>
		protected (int Cooked, int? Skipped)? GetPackageStatistics()
		{
			string StatisticsLine = EditorLogParser.GetLogLinesMatchingPattern(PackageStatisticsPattern).FirstOrDefault();

			if (StatisticsLine is null)
			{
				return null;
			}

			Match StatisticsMatch = Regex.Match(StatisticsLine, PackageStatisticsPattern);

			if (!int.TryParse(StatisticsMatch.Groups["Cooked"].Value, out int Cooked))
			{
				return null;
			}

			Group SkippedGroup = StatisticsMatch.Groups["Skipped"];
			int? Skipped = SkippedGroup.Success && int.TryParse(SkippedGroup.Value, out int SkippedCount) ? SkippedCount : null;

			return (Cooked, Skipped);
		}

		private void StopRunningRoles()
		{
			IAppInstance[] RunningInstances = CookHelpers.GetRunningInstances(UnrealApp);

			if (!RunningInstances.Any())
			{
				ReportError("Couldn't stop the running roles");
				CompleteTest(TestResult.Failed);
				return;
			}

			ReportInfo("Shutting down the running roles");

			foreach (IAppInstance RunningInstance in RunningInstances)
			{
				RunningInstance.Kill();
			}
		}
	}
}
