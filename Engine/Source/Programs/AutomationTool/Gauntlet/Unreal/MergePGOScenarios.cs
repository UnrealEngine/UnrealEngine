// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Linq;
using AutomationTool;
using EpicGames.Core;
using UnrealBuildBase;
using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// The record stored beside a scenario's profile, describing the run that captured it
	/// </summary>
	internal class PGOCaptureRecord
	{
		const string Suffix = ".capture-info.txt";

		public string BuildVersion = "";
		public string Job = "";
		public DateTime? CaptureTime;
		public VersionNumber MergeToolVersion;

		public static string GetPath(string Profile) => Profile + Suffix;

		public static PGOCaptureRecord Read(string Profile)
		{
			string RecordFile = GetPath(Profile);
			if (!File.Exists(RecordFile))
			{
				return null;
			}

			Dictionary<string, string> Values = File.ReadAllLines(RecordFile)
				.Select(Line => Line.Split('=', 2))
				.Where(Parts => Parts.Length == 2)
				.ToDictionary(Parts => Parts[0].Trim(), Parts => Parts[1].Trim(), StringComparer.OrdinalIgnoreCase);

			PGOCaptureRecord Record = new PGOCaptureRecord();
			Record.BuildVersion = Values.GetValueOrDefault("Build", "");
			Record.Job = Values.GetValueOrDefault("Job", "");
			if (DateTime.TryParse(Values.GetValueOrDefault("Time", ""), CultureInfo.InvariantCulture, DateTimeStyles.RoundtripKind, out DateTime CaptureTime))
			{
				Record.CaptureTime = CaptureTime.ToUniversalTime();
			}
			if (VersionNumber.TryParse(Values.GetValueOrDefault("MergeTool", ""), out VersionNumber MergeToolVersion))
			{
				Record.MergeToolVersion = MergeToolVersion;
			}
			return Record;
		}

		public void Write(string Profile)
		{
			string RecordFile = GetPath(Profile);
			if (File.Exists(RecordFile))
			{
				File.SetAttributes(RecordFile, FileAttributes.Normal);
			}
			File.WriteAllLines(RecordFile, [
				$"Build={BuildVersion}",
				$"Job={Job}",
				$"Time={CaptureTime?.ToString("o", CultureInfo.InvariantCulture)}",
				$"MergeTool={MergeToolVersion}"
			]);
		}
	}

	[Help("Records the run that captured a PGO scenario's profile, for MergePGOScenarios to check when it reuses the profile")]
	[ParamHelp("Platform=<platform>", "Platform whose merge tool produced the profile", Required = true)]
	[ParamHelp("Profile=<path>", "The scenario's profile", Required = true)]
	[ParamHelp("BuildVersion=<version>", "Build the scenario was profiled on")]
	[ParamHelp("Job=<id>", "Job that captured the scenario")]
	[ParamHelp("PlatformProfile=<path>", "The platform profile the scenario is merged into, beside which the instrumented build may record its toolchain (default: the scenario profile)")]
	public class RecordPGOScenario : BuildCommand
	{
		public override ExitCode Execute()
		{
			UnrealTargetPlatform Platform = UnrealTargetPlatform.Parse(ParseRequiredStringParam("Platform"));
			string Profile = Path.GetFullPath(ParseRequiredStringParam("Profile"));
			if (!File.Exists(Profile))
			{
				throw new AutomationException("The scenario profile {0} does not exist", Profile);
			}
			string PlatformProfile = Path.GetFullPath(ParseParamValue("PlatformProfile", Profile));

			PGOCaptureRecord Record = new PGOCaptureRecord
			{
				BuildVersion = ParseParamValue("BuildVersion", ""),
				Job = ParseParamValue("Job", ""),
				CaptureTime = DateTime.UtcNow,
				MergeToolVersion = PGOPlatformManager.GetProfileMerger(Platform).GetMergeToolVersion(PlatformProfile)
			};
			Record.Write(Profile);
			return ExitCode.Success;
		}
	}

	/// <summary>
	/// Builds a platform's PGO profile from the per-scenario profiles in a directory, each named &lt;Scenario&gt; plus the
	/// output's extension. Scenarios whose capture record is from another job are reused, and warned about when old.
	/// </summary>
	[Help("Merges per-scenario PGO profiles into a platform's profile")]
	[ParamHelp("Platform=<platform>", "Platform whose toolchain merges the profiles", Required = true)]
	[ParamHelp("ScenarioDir=<path>", "Directory holding the per-scenario profiles", Required = true)]
	[ParamHelp("Scenarios=<Name;...>", "Scenarios to merge; those with no profile are left out, with a warning", Required = true)]
	[ParamHelp("Output=<path>", "Merged profile to write", Required = true)]
	[ParamHelp("Job=<id>", "This job; at least one scenario must have been captured by it")]
	[ParamHelp("MaxAgeDays=<days>", "Warn about reused scenarios captured more than this many days ago (0 disables)")]
	public class MergePGOScenarios : BuildCommand
	{
		public override ExitCode Execute()
		{
			UnrealTargetPlatform Platform = UnrealTargetPlatform.Parse(ParseRequiredStringParam("Platform"));
			string ScenarioDir = Path.GetFullPath(ParseRequiredStringParam("ScenarioDir"));
			string OutputProfile = Path.GetFullPath(ParseRequiredStringParam("Output"));
			string Job = ParseParamValue("Job", "");
			int MaxAgeDays = ParseParamInt("MaxAgeDays", 0);

			IPGOProfileMerger Merger = PGOPlatformManager.GetProfileMerger(Platform);
			VersionNumber MergeToolVersion = Merger.GetMergeToolVersion(OutputProfile);

			List<string> InputProfiles = new List<string>();
			List<string> CapturedScenarios = new List<string>();
			foreach (string Scenario in ParseRequiredStringParam("Scenarios").Split(';', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
			{
				string Profile = Path.Combine(ScenarioDir, Scenario + Path.GetExtension(OutputProfile));
				if (String.Equals(Profile, OutputProfile, StringComparison.OrdinalIgnoreCase))
				{
					throw new AutomationException("Scenario {0}'s profile is also the merge output {1}", Scenario, OutputProfile);
				}
				if (!File.Exists(Profile))
				{
					// A scenario this stream has never captured, and that failed or wasn't profiled this time
					Log.Warning("Scenario {Scenario} has no profile at {Profile}, so it's left out of the merge", Scenario, Profile);
					continue;
				}
				InputProfiles.Add(Profile);

				PGOCaptureRecord Record = PGOCaptureRecord.Read(Profile);
				if (Record == null)
				{
					Log.Warning("Scenario {Scenario} has no capture record, so its age and merge tool can't be checked", Scenario);
				}
				else if (!String.IsNullOrEmpty(Job) && Record.Job == Job)
				{
					CapturedScenarios.Add(Scenario);
				}
				else
				{
					CheckReusedScenario(Scenario, Record, MaxAgeDays, MergeToolVersion);
				}
			}

			if (InputProfiles.Count == 0)
			{
				throw new AutomationException("None of the scenarios has a profile in {0}", ScenarioDir);
			}
			if (!String.IsNullOrEmpty(Job) && CapturedScenarios.Count == 0)
			{
				throw new AutomationException("No scenario was captured by this job, so there is nothing new to merge");
			}

			Log.Info("Merging {Count} scenario profiles into {Output}; captured by this job: {Captured}", InputProfiles.Count, OutputProfile, CapturedScenarios.Count > 0 ? String.Join(", ", CapturedScenarios) : "none");
			Directory.CreateDirectory(Path.GetDirectoryName(OutputProfile));
			Merger.MergeProfiles(InputProfiles, OutputProfile);
			return ExitCode.Success;
		}

		private static void CheckReusedScenario(string Scenario, PGOCaptureRecord Record, int MaxAgeDays, VersionNumber MergeToolVersion)
		{
			if (MaxAgeDays > 0)
			{
				if (Record.CaptureTime == null)
				{
					Log.Warning("Scenario {Scenario} is reused, but its capture record has no time, so its age is unknown", Scenario);
				}
				else if ((DateTime.UtcNow - Record.CaptureTime.Value).TotalDays > MaxAgeDays)
				{
					Log.Warning("Scenario {Scenario} is reused from a capture {Days} days old (build {BuildVersion}); it may no longer match the code", Scenario, (int)(DateTime.UtcNow - Record.CaptureTime.Value).TotalDays, Record.BuildVersion);
				}
			}

			// An older merge tool means the toolchain has been upgraded since, so fewer of the profile's functions may still match
			if (Record.MergeToolVersion != null && MergeToolVersion != null && Record.MergeToolVersion < MergeToolVersion)
			{
				Log.Warning("Scenario {Scenario} is reused from a capture merged with llvm-profdata {RecordedVersion}, older than this merge's {CurrentVersion}; it may match less of the code", Scenario, Record.MergeToolVersion, MergeToolVersion);
			}
		}
	}
}
