// Copyright Epic Games, Inc. All Rights Reserved.

using AutomationTool;
using EpicGames.Horde.Jobs;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Gauntlet
{
	public static class Horde
	{

		static public bool IsHordeJob
		{
			get
			{
				return !string.IsNullOrEmpty(JobId);
			}
		}

		static public string JobId
		{
			get
			{
				return Environment.GetEnvironmentVariable("UE_HORDE_JOBID");
			}
		}

		static public string StepId
		{
			get
			{
				return Environment.GetEnvironmentVariable("UE_HORDE_STEPID");
			}
		}

		public enum JobStepMessageLevels
		{
			None,
			Info,
			Warning,
			Error
		}


#nullable enable
		private static string? curStepMessage { get; set; } = null;
		private static string? curStepSeverity { get; set; } = null;
#nullable disable

		/// <summary>
		/// Update the step message (short message written in-line in step view)
		/// These messages should be generic so we can aggregate multiple instances of it.
		/// Good message example "TestTimedOut", or "IslandNotFound", or "LoginFailed"
		/// Bad message example "This test timed out after 3 hours", "7 of 8 islands found"
		/// </summary>
		/// <param name="inMessage"></param>
		/// <param name="inSeverity"></param>
		public static void UpdateStepMessage(string inMessage, JobStepMessageLevels inSeverity)
		{
			curStepMessage = inMessage;
			curStepSeverity = inSeverity.ToString();
		}

		/// <summary>
		/// Labels a test as being invalid, and provides reason why to the summary report, with a concise message to also be shown in step view. This should ONLY
		/// be used right before an exception is thrown. If it is being used outside of a currently running test (as in, the test is actively ticking), you want to set
		/// bGenerateSummary to true
		/// </summary>
		/// <param name="IssueType">Describes the type of issue (ex. NotEnoughDevices) - should be general so it can be shown in one line</param>
		/// <param name="IssueDescription">In-depth description of the issue. If the issue type was NotEnoughDevices, for example, this is where you would say what sort of device
		/// you were looking for.</param>
		/// <param name="bGenerateSummary"> Whether or not we should immediately generate the summary log. If this is being called from outside of a test node, set to yes.</param>
		public static void ReportInvalidatingIssue(string IssueType, string IssueDescription, bool bGenerateSummary = true)
		{
			string InvalidatingIssueString = $"**Invalidating issue found:** {IssueType}\n";
			OnStepSummary += () => InvalidatingIssueString;
			if (!string.IsNullOrEmpty(IssueDescription))
			{
				OnStepSummary += () => $"More details: {IssueDescription}";
			}

			UpdateStepMessage(IssueType, JobStepMessageLevels.Error);
			if (bGenerateSummary)
			{
				GenerateSummary();
			}
		}

		/// <summary>
		/// Whether to generate test data v1 model when writing test results for Horde
		/// </summary>
		static public bool UseTestDataV1
		{
			get
			{
				return Globals.Params.ParseParam("UseTestDataV1");
			}
		}

		public class JobStepReport
		{
			public string scope { get; } = "Step";
			public string name { get; set; }
			public string placement { get; } = "Summary";
			public string fileName { get; set; }
#nullable enable
			public string? message { get; set; }
			public string? severity { get; set; }

#nullable disable

		}
		static bool bHasGeneratedStepReport = false;

		public delegate string SummaryLineDelegate();
		/// <summary>
		/// Delegate called when the Horde step summary is generated.
		/// Returned string is appended as a line to the summary report.
		/// </summary>
		/// <returns></returns>
		public static SummaryLineDelegate OnStepSummary;

		/// <summary>
		/// Delegate called when the Horde step summary is finalized.
		/// Returned string is appended as a line to the summary report.
		/// </summary>
		/// <returns></returns>
		public static SummaryLineDelegate OnStepSummaryFinalization;

		public static void AddJobBuildMetaData(IBuildSource buildSource)
		{
			try
			{
				if (!IsHordeJob)
				{
					return;
				}

				if (buildSource != null)
				{
					CommandUtils.AddHordeJobMetadata(EpicGames.Horde.Jobs.JobId.Parse(JobId), null, new Dictionary<string, List<string>> { { StepId, new List<string> { $"BuildName=${buildSource.BuildName}?display=true" } } }).Wait();
				}

			}
			catch (Exception Ex)
			{
				Log.Info("Exception while tagging Horde job with build metadata\n{0}\n", Ex.Message);
			}
		}

		public static string GenerateArtifactLink(string ArtifactPath)
		{
			// file:// is attractive here, and file://\\computer\share\folder\file.txt does work ok in Chrome, but it does not Firefox
			// so, lacking a uniform way to link to a network filesystem, just put the path here as static text and escaped for markdown
			return $"* **Netshare Artifacts**: {System.Text.RegularExpressions.Regex.Replace(ArtifactPath, @"([|\\*\+])", @"\$1")}";
		}

		public static void GenerateSummary()
		{
			try
			{
				if (!IsHordeJob)
				{
					return;
				}

				if (bHasGeneratedStepReport)
				{
					Log.Info("Trying to generate a step report when we have already generated one. ");
					return;
				}

				StringBuilder Markdown = new StringBuilder();

				if (OnStepSummary != null)
				{
					foreach (SummaryLineDelegate callback in OnStepSummary.GetInvocationList())
					{
						Markdown.AppendLine(callback());
					}
				}
				if (OnStepSummaryFinalization != null)
				{
					foreach (SummaryLineDelegate callback in OnStepSummaryFinalization.GetInvocationList())
					{
						Markdown.AppendLine(callback());
					}
				}

				// detect if any testdata was generated
				if (!UseTestDataV1)
				{
					DirectoryInfo TestDataOutputFolder = new DirectoryInfo(Path.Combine(CommandUtils.CmdEnv.EngineSavedFolder, "TestData"));
					if (TestDataOutputFolder.Exists && TestDataOutputFolder.GetFiles("*.json", SearchOption.TopDirectoryOnly).Any())
					{
						Markdown.AppendLine($"* **Test Results**: [Open report](/test-automation?job={JobId}&step={StepId})");
					}
					else
					{
						Log.Verbose("Did not add Horde report link as any test data files in '{0}' was found.\n", TestDataOutputFolder.FullName);
					}
				}

				if (Markdown.Length > 0)
				{
					string LogFolder = CommandUtils.CmdEnv.LogFolder;
					string MarkdownFilename = "GauntletStepDetails.md";

					File.WriteAllText(Path.Combine(LogFolder, MarkdownFilename), Markdown.ToString());
					JsonSerializerOptions options = new()
					{
						DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull
					};
					JobStepReport report = new JobStepReport() { name = "Gauntlet Step Details", fileName = MarkdownFilename, message = curStepMessage, severity = curStepSeverity };
					File.WriteAllText(Path.Combine(LogFolder, "GauntletStepDetails.report.json"), JsonSerializer.Serialize(report, options));
				}
				bHasGeneratedStepReport = true;
			}
			catch (Exception Ex)
			{
				Log.Info("Exception while generating Horde summary\n{0}\n", Ex);
			}
		}

	}
}
