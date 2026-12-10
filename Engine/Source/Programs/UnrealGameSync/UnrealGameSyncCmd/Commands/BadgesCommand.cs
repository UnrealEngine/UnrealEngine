// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Net.Http;
using System.Text.Json;
using System.Text.Json.Serialization;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Horde;
using EpicGames.Horde.Ugs;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;
using UnrealGameSync;
using UnrealGameSync.Metadata;
using UnrealGameSyncCmd.Exceptions;

using UserErrorException = UnrealGameSyncCmd.Exceptions.UserErrorException;

namespace UnrealGameSyncCmd.Commands
{
	/// <summary>
	/// Options for "ugs badges". The usage line printed by Program.PrintHelp lists these automatically.
	/// </summary>
	internal class BadgesCommandOptions
	{
		/// <summary>
		/// Number of changes with badge data to show in list mode, newest first.
		/// </summary>
		[CommandLine("-Count=")]
		public int Count { get; set; } = 10;

		/// <summary>
		/// Number of recent submitted changes to search for badges. Only changes that CI has built have badges, so
		/// this is wider than -Count; widen it on streams where CI runs rarely.
		/// </summary>
		[CommandLine("-Window=")]
		public int Window { get; set; } = 500;

		/// <summary>
		/// Only show and judge these badges, by name without any ":label" suffix (case-insensitive). May be given
		/// several times or as a comma-separated list.
		/// </summary>
		[CommandLine("-Badge=", ListSeparator = ',')]
		public List<string> Badges { get; set; } = new List<string>();

		/// <summary>
		/// Add the project's RequiredBadges setting (eg. EdTest on Fortnite streams) to the selected badges.
		/// </summary>
		[CommandLine("-Required")]
		public bool Required { get; set; }

		/// <summary>
		/// Print only the newest change in the window where every selected badge passes, as a bare changelist
		/// number, so CL=$(ugs badges -Required -Latest) works. Exits with code 1 if there is none, and 3 if the
		/// question could not be answered (service unreachable, bad arguments, missing config). Cannot be combined
		/// with a changelist argument.
		/// </summary>
		[CommandLine("-Latest")]
		public bool Latest { get; set; }

		/// <summary>
		/// Re-read each badge's state from the Horde job it links to instead of trusting the metadata service.
		/// Needs a Horde login; use it to double-check a result, for example after a job was re-run.
		/// </summary>
		[CommandLine("-Verify")]
		public bool Verify { get; set; }

		/// <summary>
		/// Write one JSON document to stdout. Program.Main routes all logging to stderr when this is present.
		/// </summary>
		[CommandLine("-Json")]
		public bool Json { get; set; }

		/// <summary>
		/// With a changelist argument: set the exit code from the selected badges - 0 if all pass, 2 if any is
		/// still running, 1 if any failed, was skipped or is missing, and 3 if the question could not be answered
		/// (service unreachable, bad arguments, missing config).
		/// </summary>
		[CommandLine("-Check")]
		public bool Check { get; set; }
	}

	/// <summary>
	/// Shows CI badge status from the UGS metadata service - the same badges the UGS build list draws - for recent
	/// changes, one change, or the newest change whose badges pass. States come from the service as published by
	/// Horde; -Verify re-reads each badge from the job it links to.
	/// </summary>
	internal class BadgesCommand : Command
	{
		/// <summary>
		/// Result of -Check, in exit-code order: any failed or missing badge beats any pending one.
		/// </summary>
		enum CheckResult
		{
			Pass = 0,
			Fail = 1,
			Pending = 2,
		}

		/// <summary>
		/// Exit code for -Check and -Latest when the badges could not be evaluated at all, so a script can tell a
		/// real badge failure from the service being unreachable or the command being misused.
		/// </summary>
		const int CouldNotEvaluateExitCode = 3;

		/// <summary>
		/// Exit code for a mistyped or unknown option, which Program.Main reports before the command runs: in -Check and -Latest modes a
		/// script reads 1 as a real result, so misuse there is "could not evaluate"
		/// </summary>
		internal static int GetArgumentErrorExitCode(IReadOnlyList<string> arguments)
		{
			return arguments.Any(x => x.Equals("-Check", StringComparison.OrdinalIgnoreCase) || x.Equals("-Latest", StringComparison.OrdinalIgnoreCase)) ? CouldNotEvaluateExitCode : 1;
		}

		static readonly JsonSerializerOptions s_jsonOutputOptions = new JsonSerializerOptions
		{
			PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
			WriteIndented = true,
			Converters = { new JsonStringEnumConverter() },
		};

		class JsonBadge
		{
			public string Name { get; set; } = String.Empty;
			public string? Label { get; set; }
			public UgsBadgeState State { get; set; }
			public string? Url { get; set; }
			public bool Verified { get; set; }
		}

		class JsonChange
		{
			public int Change { get; set; }
			public UgsReviewVerdict Verdict { get; set; }
			public bool? Passing { get; set; }
			public List<JsonBadge> Badges { get; set; } = new List<JsonBadge>();
		}

		class JsonWindow
		{
			public int MinChange { get; set; }
			public int MaxChange { get; set; }
		}

		class JsonVerification
		{
			public bool Enabled { get; set; }
			public int JobsFetched { get; set; }
			public int JobsFailed { get; set; }
			public string? Error { get; set; }
		}

		class JsonOutput
		{
			public string Stream { get; set; } = String.Empty;
			public string Project { get; set; } = String.Empty;
			public string ApiUrl { get; set; } = String.Empty;
			public JsonWindow Window { get; set; } = new JsonWindow();
			public JsonVerification Verification { get; set; } = new JsonVerification();
			public List<JsonChange> Changes { get; set; } = new List<JsonChange>();
		}

		public override async Task ExecuteAsync(CommandContext context)
		{
			ILogger logger = context.Logger!;

			BadgesCommandOptions options = new BadgesCommandOptions();
			context.Arguments!.ApplyTo(options);

			// In the modes that answer through the exit code, an error is reported as "could not evaluate" rather
			// than sharing code 1 with a failed badge. Everything else keeps the normal error handling in Program.Main.
			try
			{
				await ExecuteAsync(context, options, logger);
			}
			catch (UserErrorException ex) when (options.Check || options.Latest)
			{
				logger.LogError("{Message}", ex.Message);
				throw new CommandExitException(CouldNotEvaluateExitCode);
			}
			catch (UnrealGameSync.UserErrorException ex) when (options.Check || options.Latest)
			{
				logger.LogError("{Message}", ex.Message);
				throw new CommandExitException(CouldNotEvaluateExitCode);
			}
		}

		static async Task ExecuteAsync(CommandContext context, BadgesCommandOptions options, ILogger logger)
		{
			CommandLineArguments arguments = context.Arguments!;
			ProjectInfo projectInfo = context.ProjectInfo!;
			CancellationToken cancellationToken = CancellationToken.None;

			int? changeNumber = null;
			if (arguments.TryGetPositionalArgument(out string? changeText))
			{
				if (!Int32.TryParse(changeText, out int parsedChange) || parsedChange <= 0)
				{
					throw new UserErrorException("Invalid changelist number '{Change}'.", changeText);
				}
				changeNumber = parsedChange;
			}
			arguments.CheckAllArgumentsUsed(logger);

			if (options.Check && changeNumber == null)
			{
				throw new UserErrorException("-Check requires a changelist number (eg. ugs badges 12345 -Check).");
			}
			if (options.Latest && changeNumber != null)
			{
				throw new UserErrorException("-Latest searches recent changes and cannot be combined with a changelist number.");
			}
			if (options.Count < 1)
			{
				throw new UserErrorException("-Count must be at least 1.");
			}
			if (options.Window < 1)
			{
				throw new UserErrorException("-Window must be at least 1.");
			}

			// Metadata service, resolved the same way the WinForms client does
			Uri? apiUri = UgsMetadataUtils.ResolveApiUrl(context.ProjectConfig, projectInfo.ProjectIdentifier, DeploymentSettings.Instance);
			if (apiUri == null)
			{
				throw new UserErrorException("No metadata service is configured for this project. Set ApiUrl in the project's UnrealGameSync.ini, or ApiUrl/HordeUrl in Deployment.json.");
			}
			string apiUrl = apiUri.OriginalString;

			// Badges to show and judge. -Required adds the project's own gate so scripts don't have to repeat it.
			List<string> selectedBadges = new List<string>(UgsMetadataUtils.ParseBadgeList(String.Join(',', options.Badges)));
			if (options.Required)
			{
				string? requiredBadges = GetProjectSetting(context, "RequiredBadges");
				if (String.IsNullOrWhiteSpace(requiredBadges))
				{
					throw new UserErrorException("-Required was specified but the project has no RequiredBadges setting.");
				}
				foreach (string requiredBadge in UgsMetadataUtils.ParseBadgeList(requiredBadges))
				{
					if (!selectedBadges.Contains(requiredBadge, StringComparer.OrdinalIgnoreCase))
					{
						selectedBadges.Add(requiredBadge);
					}
				}
			}
			string? badgeGroups = GetProjectSetting(context, "BadgeGroups");
			IReadOnlyList<string> serviceBadges = UgsMetadataUtils.ParseBadgeList(GetProjectSetting(context, "ServiceBadges"));

			// Range of changes to ask the service for. It has no limit of its own, so the range must always be bounded.
			int minChange;
			int maxChange;
			if (changeNumber != null)
			{
				minChange = changeNumber.Value;
				maxChange = changeNumber.Value;
			}
			else
			{
				UserWorkspaceSettings settings = context.UserWorkspaceSettings!;
				List<ChangesRecord> recentChanges = await context.PerforceClient!.GetChangesAsync(EpicGames.Perforce.ChangesOptions.None, options.Window, ChangeStatus.Submitted, $"//{settings.ClientName}/...");
				if (recentChanges.Count == 0)
				{
					throw new UserErrorException("No submitted changes were found for the current workspace.");
				}
				minChange = recentChanges.Min(x => x.Number);
				maxChange = recentChanges.Max(x => x.Number);
			}

			(string stream, string project) = UgsMetadataClient.SplitStreamAndProject(projectInfo.TelemetryProjectIdentifier);

			GetUgsMetadataListResponse response;
			using (UgsMetadataClient metadataClient = new UgsMetadataClient(apiUrl))
			{
				try
				{
					// Only the Horde-backed service (v2) serves /api/metadata; the legacy metadata server has no badge query.
					int apiVersion = await metadataClient.GetApiVersionAsync(cancellationToken);
					if (apiVersion < 2)
					{
						throw new UserErrorException("The metadata service at {ApiUrl} is API version {Version}; this command needs version 2 (Horde).", apiUrl, apiVersion);
					}

					response = await metadataClient.GetMetadataAsync(stream, project, minChange, maxChange, cancellationToken);
				}
				catch (Exception ex) when (ex is HttpRequestException || ex is OperationCanceledException || ex is JsonException || ex is NotSupportedException || ex is InvalidOperationException)
				{
					// NotSupportedException is what a 200 with a non-JSON body (eg. an HTML page from a wrong ApiUrl) produces
					throw new UserErrorException("Unable to query the metadata service at {ApiUrl}: {Message}", apiUrl, ex.Message);
				}
			}

			// Order and filter each change's badges. A change keeps its row even if the filter leaves nothing, so a
			// single-change query can report the requested badge as missing rather than the change as unknown. A
			// change the service knows only through votes or syncs, with no badges at all, is not shown. The verdict
			// is fixed by MergeByChange from the full badge set, so filtering here does not move it.
			List<UgsChangeBadges> changes = new List<UgsChangeBadges>();
			foreach (UgsChangeBadges change in UgsMetadataUtils.MergeByChange(response.Items, project))
			{
				if (change.Badges.Count == 0)
				{
					continue;
				}

				IEnumerable<UgsBadge> badges = UgsMetadataUtils.OrderBadges(change.Badges, badgeGroups, serviceBadges, selectedBadges);
				if (selectedBadges.Count > 0)
				{
					badges = badges.Where(x => selectedBadges.Contains(x.Name, StringComparer.OrdinalIgnoreCase));
				}
				changes.Add(change.WithBadges(badges.ToList()));
			}

			// Program.Main sends all logging to stderr when -Json or -Latest is on the command line, so warnings can go
			// through the logger in every mode without landing in a script's captured stdout.
			Action<string> warn = message => logger.LogWarning("{Message}", message);

			bool machineOutput = options.Json || options.Latest;
			using HordeHttpClient? hordeHttpClient = options.Verify ? await CreateHordeHttpClientAsync(context, machineOutput, warn, cancellationToken) : null;
			using HordeBadgeVerifier? verifier = (hordeHttpClient == null) ? null : new HordeBadgeVerifier(hordeHttpClient);

			if (changeNumber != null)
			{
				await ExecuteSingleChangeAsync(options, logger, changes, changeNumber.Value, selectedBadges, verifier, stream, project, apiUrl, minChange, maxChange, warn, cancellationToken);
			}
			else if (options.Latest)
			{
				await ExecuteLatestAsync(options, changes, selectedBadges, verifier, stream, project, apiUrl, minChange, maxChange, warn, cancellationToken);
			}
			else
			{
				await ExecuteListAsync(options, logger, changes, selectedBadges, verifier, stream, project, apiUrl, minChange, maxChange, warn, cancellationToken);
			}
		}

		static string? GetProjectSetting(CommandContext context, string name)
		{
			if (context.ProjectConfig != null && ConfigUtils.TryGetProjectSetting(context.ProjectConfig, context.ProjectInfo!.ProjectIdentifier, name, out string? value))
			{
				return value;
			}
			return null;
		}

		/// <summary>
		/// Gets an authenticated Horde client for -Verify, or null (with a warning) if Horde isn't configured or the
		/// user isn't logged in. Verification is best-effort; the feed's states are still shown without it.
		/// </summary>
		static async Task<HordeHttpClient?> CreateHordeHttpClientAsync(CommandContext context, bool machineOutput, Action<string> warn, CancellationToken cancellationToken)
		{
			IHordeClient? hordeClient = context.HordeClient;
			if (hordeClient == null)
			{
				warn("Badge states were not verified against Horde: no Horde server is configured (HordeUrl in Deployment.json). Showing the metadata service's states.");
				return null;
			}

			bool loggedIn;
			try
			{
				// Only offer a browser login when a person is watching the terminal.
				bool interactive = !machineOutput && !Console.IsOutputRedirected;
				loggedIn = await hordeClient.LoginAsync(interactive, cancellationToken);
			}
			catch (Exception ex)
			{
				warn($"Badge states were not verified against Horde: login failed ({ex.Message}). Showing the metadata service's states.");
				return null;
			}

			if (!loggedIn)
			{
				warn("Badge states were not verified against Horde: not logged in. Run a UGS command interactively to log in. Showing the metadata service's states.");
				return null;
			}
			return hordeClient.CreateHttpClient();
		}

		static async Task<UgsChangeBadges> VerifyAsync(HordeBadgeVerifier? verifier, UgsChangeBadges change, CancellationToken cancellationToken)
		{
			if (verifier == null || change.Badges.Count == 0)
			{
				return change;
			}
			return change.WithBadges(await verifier.VerifyAsync(change.Badges, cancellationToken));
		}

		/// <summary>
		/// Verifies several changes with one pass over their badges, so a job shared by several rows is only read once.
		/// </summary>
		static async Task<List<UgsChangeBadges>> VerifyAllAsync(HordeBadgeVerifier? verifier, IReadOnlyList<UgsChangeBadges> changes, CancellationToken cancellationToken)
		{
			if (verifier == null)
			{
				return changes.ToList();
			}

			List<UgsBadge> allBadges = changes.SelectMany(x => x.Badges).ToList();
			IReadOnlyList<UgsBadge> verifiedBadges = await verifier.VerifyAsync(allBadges, cancellationToken);

			List<UgsChangeBadges> result = new List<UgsChangeBadges>();
			int offset = 0;
			foreach (UgsChangeBadges change in changes)
			{
				result.Add(change.WithBadges(verifiedBadges.Skip(offset).Take(change.Badges.Count).ToList()));
				offset += change.Badges.Count;
			}
			return result;
		}

		static void WarnIfVerificationFailed(HordeBadgeVerifier? verifier, Action<string> warn)
		{
			if (verifier != null && verifier.JobsFailed > 0)
			{
				warn($"Could not read {verifier.JobsFailed} Horde job(s) ({verifier.FirstError}). The affected badges show the metadata service's states.");
			}
		}

		/// <summary>
		/// Judges a change against the selected badges, or against every badge it has when nothing was selected.
		/// </summary>
		static CheckResult Evaluate(UgsChangeBadges change, IReadOnlyList<string> selectedBadges, out string detail)
		{
			IEnumerable<string> requiredBadges = (selectedBadges.Count > 0) ? selectedBadges : change.Badges.Select(x => x.Name).Distinct(StringComparer.OrdinalIgnoreCase);

			List<string> failures = new List<string>();
			List<string> pending = new List<string>();
			if (!requiredBadges.Any())
			{
				failures.Add("no badges");
			}
			foreach (string requiredBadge in requiredBadges)
			{
				List<UgsBadge> matches = change.Badges.Where(x => String.Equals(x.Name, requiredBadge, StringComparison.OrdinalIgnoreCase)).ToList();
				if (matches.Count == 0)
				{
					failures.Add($"{requiredBadge} missing");
					continue;
				}
				foreach (UgsBadge badge in matches)
				{
					if (badge.IsPending)
					{
						pending.Add(badge.FullName);
					}
					else if (!badge.IsPassing)
					{
						failures.Add($"{badge.FullName} {badge.State.ToString().ToLowerInvariant()}");
					}
				}
			}

			if (failures.Count > 0)
			{
				detail = String.Join("; ", failures);
				return CheckResult.Fail;
			}
			if (pending.Count > 0)
			{
				detail = String.Join(", ", pending);
				return CheckResult.Pending;
			}
			detail = String.Empty;
			return CheckResult.Pass;
		}

		static bool? GetPassing(CheckResult result)
		{
			switch (result)
			{
				case CheckResult.Pass:
					return true;
				case CheckResult.Fail:
					return false;
				default:
					return null;
			}
		}

		#region Modes

		static async Task ExecuteSingleChangeAsync(BadgesCommandOptions options, ILogger logger, List<UgsChangeBadges> changes, int changeNumber, IReadOnlyList<string> selectedBadges, HordeBadgeVerifier? verifier, string stream, string project, string apiUrl, int minChange, int maxChange, Action<string> warn, CancellationToken cancellationToken)
		{
			UgsChangeBadges? change = changes.FirstOrDefault(x => x.Change == changeNumber);
			if (change == null)
			{
				if (options.Json)
				{
					WriteJson(stream, project, apiUrl, minChange, maxChange, options, verifier, Array.Empty<UgsChangeBadges>(), selectedBadges);
				}
				else
				{
					logger.LogInformation("No badges recorded for CL {Change}", changeNumber);
				}
				if (options.Check)
				{
					throw new CommandExitException((int)CheckResult.Fail);
				}
				return;
			}

			change = await VerifyAsync(verifier, change, cancellationToken);
			WarnIfVerificationFailed(verifier, warn);

			CheckResult result = Evaluate(change, selectedBadges, out string detail);
			if (options.Json)
			{
				WriteJson(stream, project, apiUrl, minChange, maxChange, options, verifier, new[] { change }, selectedBadges);
			}
			else
			{
				PrintChange(logger, change, stream, project, options.Verify);
				if (options.Check)
				{
					string badgeList = (selectedBadges.Count > 0) ? String.Join(", ", selectedBadges) : "all badges";
					string resultText = result.ToString().ToUpperInvariant();
					if (detail.Length > 0)
					{
						logger.LogInformation("Check ({Badges}): {Result} - {Detail}", badgeList, resultText, detail);
					}
					else
					{
						logger.LogInformation("Check ({Badges}): {Result}", badgeList, resultText);
					}
				}
			}

			if (options.Check && result != CheckResult.Pass)
			{
				throw new CommandExitException((int)result);
			}
		}

		static async Task ExecuteLatestAsync(BadgesCommandOptions options, List<UgsChangeBadges> changes, IReadOnlyList<string> selectedBadges, HordeBadgeVerifier? verifier, string stream, string project, string apiUrl, int minChange, int maxChange, Action<string> warn, CancellationToken cancellationToken)
		{
			// Newest first; stop at the first change that passes so only the jobs that matter are read. Each
			// candidate usually links to a different job, so once Horde has failed to answer, stop asking it for
			// the remaining candidates rather than paying the timeout for each of them.
			HordeBadgeVerifier? activeVerifier = verifier;
			foreach (UgsChangeBadges candidate in changes.Where(x => x.Badges.Count > 0))
			{
				UgsChangeBadges change = await VerifyAsync(activeVerifier, candidate, cancellationToken);
				if (activeVerifier != null && activeVerifier.JobsFailed > 0)
				{
					warn($"Could not read a Horde job ({activeVerifier.FirstError}). This and later candidates show the metadata service's states.");
					activeVerifier = null;
				}

				if (Evaluate(change, selectedBadges, out _) == CheckResult.Pass)
				{
					if (options.Json)
					{
						WriteJson(stream, project, apiUrl, minChange, maxChange, options, verifier, new[] { change }, selectedBadges);
					}
					else
					{
						await Console.Out.WriteLineAsync(change.Change.ToString(System.Globalization.CultureInfo.InvariantCulture));
					}
					return;
				}
			}

			string message = $"No change in the last {options.Window} submitted changes (CL {minChange}..{maxChange}) has all selected badges passing";
			if (selectedBadges.Count > 0)
			{
				message += $": {String.Join(", ", selectedBadges)}";
			}
			if (options.Json)
			{
				WriteJson(stream, project, apiUrl, minChange, maxChange, options, verifier, Array.Empty<UgsChangeBadges>(), selectedBadges);
			}
			warn(message);
			throw new CommandExitException((int)CheckResult.Fail);
		}

		static async Task ExecuteListAsync(BadgesCommandOptions options, ILogger logger, List<UgsChangeBadges> changes, IReadOnlyList<string> selectedBadges, HordeBadgeVerifier? verifier, string stream, string project, string apiUrl, int minChange, int maxChange, Action<string> warn, CancellationToken cancellationToken)
		{
			List<UgsChangeBadges> rows = changes.Where(x => x.Badges.Count > 0).Take(options.Count).ToList();
			rows = await VerifyAllAsync(verifier, rows, cancellationToken);
			WarnIfVerificationFailed(verifier, warn);

			if (options.Json)
			{
				WriteJson(stream, project, apiUrl, minChange, maxChange, options, verifier, rows, selectedBadges);
				return;
			}

			if (rows.Count == 0)
			{
				logger.LogInformation("No badges recorded for the last {Count} submitted changes (CL {MinChange}..{MaxChange}).", options.Window, minChange, maxChange);
				return;
			}

			logger.LogInformation("  Change     Verdict  Badges");
			bool anyUnverified = false;
			foreach (UgsChangeBadges change in rows)
			{
				string badges = String.Join(' ', change.Badges.Select(x => FormatBadgeToken(x, options.Verify)));
				logger.LogInformation("  {Change,-10} {Verdict,-8} {Badges}", change.Change, change.Verdict, badges);
				anyUnverified |= change.Badges.Any(x => !x.Verified);
			}

			logger.LogInformation("");
			if (rows.Count < options.Count)
			{
				logger.LogInformation("  {Found} of {Requested} requested changes had badge data in the last {Count} submitted changes (CL {MinChange}..{MaxChange}).", rows.Count, options.Count, options.Window, minChange, maxChange);
			}
			if (options.Verify && anyUnverified)
			{
				logger.LogInformation("  ? = not verified against Horde (metadata service state)");
			}
		}

		#endregion

		#region Output

		static string FormatState(UgsBadgeState state)
		{
			switch (state)
			{
				case UgsBadgeState.Success:
					return "OK";
				case UgsBadgeState.Warning:
					return "WARN";
				case UgsBadgeState.Failure:
					return "FAIL";
				case UgsBadgeState.Skipped:
					return "SKIP";
				default:
					return "PENDING";
			}
		}

		/// <summary>
		/// State token for a badge. With -Verify, a badge that could not be verified is marked with a trailing '?'.
		/// </summary>
		static string FormatStateWithMarker(UgsBadge badge, bool verify)
		{
			string state = FormatState(badge.State);
			return (verify && !badge.Verified) ? state + "?" : state;
		}

		static string FormatBadgeToken(UgsBadge badge, bool verify)
		{
			return $"{badge.FullName}={FormatStateWithMarker(badge, verify)}";
		}

		static void PrintChange(ILogger logger, UgsChangeBadges change, string stream, string project, bool verify)
		{
			string projectText = (project.Length > 0) ? $" ({project})" : String.Empty;
			logger.LogInformation("CL {Change}  {Stream}{Project}  Verdict: {Verdict}", change.Change, stream, projectText, change.Verdict);

			if (change.Badges.Count == 0)
			{
				logger.LogInformation("  (no matching badges)");
				return;
			}

			int nameWidth = Math.Max(change.Badges.Max(x => x.FullName.Length), 8);
			bool anyUnverified = false;
			foreach (UgsBadge badge in change.Badges)
			{
				string name = badge.FullName.PadRight(nameWidth);
				string state = FormatStateWithMarker(badge, verify).PadRight(9);
				logger.LogInformation("  {Name}  {State} {Url}", name, state, badge.Url?.ToString() ?? String.Empty);
				anyUnverified |= !badge.Verified;
			}
			if (verify && anyUnverified)
			{
				logger.LogInformation("  ? = not verified against Horde (metadata service state)");
			}
		}

		static void WriteJson(string stream, string project, string apiUrl, int minChange, int maxChange, BadgesCommandOptions options, HordeBadgeVerifier? verifier, IReadOnlyList<UgsChangeBadges> changes, IReadOnlyList<string> selectedBadges)
		{
			JsonOutput output = new JsonOutput
			{
				Stream = stream,
				Project = project,
				ApiUrl = apiUrl,
				Window = new JsonWindow { MinChange = minChange, MaxChange = maxChange },
				Verification = new JsonVerification
				{
					Enabled = options.Verify && verifier != null,
					JobsFetched = verifier?.JobsFetched ?? 0,
					JobsFailed = verifier?.JobsFailed ?? 0,
					Error = verifier?.FirstError,
				},
			};

			foreach (UgsChangeBadges change in changes)
			{
				JsonChange jsonChange = new JsonChange
				{
					Change = change.Change,
					Verdict = change.Verdict,
					Passing = GetPassing(Evaluate(change, selectedBadges, out _)),
				};
				foreach (UgsBadge badge in change.Badges)
				{
					jsonChange.Badges.Add(new JsonBadge
					{
						Name = badge.Name,
						Label = badge.FullName.Contains(':', StringComparison.Ordinal) ? badge.Label : null,
						State = badge.State,
						Url = badge.Url?.ToString(),
						Verified = badge.Verified,
					});
				}
				output.Changes.Add(jsonChange);
			}

			Console.Out.WriteLine(JsonSerializer.Serialize(output, s_jsonOutputOptions));
		}

		#endregion
	}
}
