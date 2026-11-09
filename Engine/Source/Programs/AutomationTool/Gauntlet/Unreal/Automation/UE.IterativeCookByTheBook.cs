// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Linq;
using Gauntlet;

namespace UE
{
	public class IterativeCookByTheBook : CookByTheBookEditors
	{
		private const string IterativeCookKey = "Iterative cook enabled";
		private const string StatisticsShownKey = "Statistics of cooked packets are shown";
		private const string PacketsSkippedKey =
			"The second pass cooks no packets and iteratively skips every packet cooked at the first pass";
		private const string PreviousResultsKeptKey = "The second pass keeps the previously cooked packets";
		private const string IterativePattern = "IsIterativeCook=true";
		private const string PreviousResultsKeptPattern = "INCREMENTAL COOK: -legacyiterative was specified and global settings are still valid";

		private List<(int Cooked, int? Skipped)> PacketsStatistics;

		public IterativeCookByTheBook(UnrealTestContext InContext) : base(InContext)
		{
			PacketsStatistics = [];
			CookRuns = [
				new CookRunConfig { IsZenStoreUsed = false, IsIncrementalCook = false },
				new CookRunConfig { IsZenStoreUsed = false, IsIncrementalCook = false }
			];
			BaseEditorCommandLine += " -cookcultures=en -IgnoreIniSettingsOutOfDate -legacyiterative";
		}

		protected override void InitTest()
		{
			base.InitTest();

			Checker.AddValidation(IterativeCookKey, IsIterativeCook);
			Checker.AddValidation(StatisticsShownKey, ArePacketStatisticsShown);

			if (CookRunIndex > 0)
			{
				Checker.AddValidation(PreviousResultsKeptKey, ArePreviousResultsKept);
			}
		}

		public override void TickTest()
		{
			base.TickTest();

			if (CookRunIndex == 0 && Checker.HasValidated(StatisticsShownKey))
			{
				RestartEditorRole();
				Checker.AddValidation(PacketsSkippedKey, AreCookedPacketsSkipped);
			}
		}

		public override UnrealTestConfiguration GetConfiguration()
		{
			UnrealTestConfiguration Config = base.GetConfiguration();
			Config.MaxDuration = 60 * 20;

			return Config;
		}

		public override void CleanupTest()
		{
			PacketsStatistics = [];
			base.CleanupTest();
		}

		private bool ArePacketStatisticsShown()
		{
			if (GetPackageStatistics() is not { } Statistics)
			{
				return false;
			}

			PacketsStatistics.Add(Statistics);
			return true;
		}

		private bool AreCookedPacketsSkipped()
		{
			if (PacketsStatistics.Count != 2)
			{
				return false;
			}

			(int Cooked, int? Skipped) FirstPass = PacketsStatistics.First();
			(int Cooked, int? Skipped) SecondPass = PacketsStatistics.Last();

			return FirstPass.Cooked > 0 && FirstPass.Cooked == SecondPass.Skipped && SecondPass.Cooked == 0;
		}

		private bool IsIterativeCook()
		{
			return EditorLogParser.GetLogLinesContaining(IterativePattern).Any();
		}

		// IsIterativeCook=true only echoes the -legacyiterative switch, so it prints on both passes; this line shows the second pass reused the first pass's results
		private bool ArePreviousResultsKept()
		{
			return EditorLogParser.GetLogLinesContaining(PreviousResultsKeptPattern).Any();
		}
	}
}
