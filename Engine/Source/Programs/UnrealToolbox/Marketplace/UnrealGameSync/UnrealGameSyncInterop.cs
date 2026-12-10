// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.Text.RegularExpressions;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	sealed class UnrealGameSyncCommandException : Exception
	{
		public UnrealGameSyncCommandException(string message, Exception? innerException = null)
			: base(message, innerException)
		{
		}
	}

	/// <summary>
	/// Tool information parsed from <c>ugs tools -List</c> output.
	/// </summary>
	/// <param name="Id">ToolId derived from the tool name</param>
	/// <param name="ToolGuid">Guid identifying the tool in the ugs tools CLI</param>
	/// <param name="Name">Display name</param>
	/// <param name="Description">Description text</param>
	/// <param name="Enabled">Whether the tool is currently enabled/installed in UGS</param>
	/// <param name="DependencyNames">Display names of tools this tool depends on</param>
	/// <param name="ToolboxMapping">Validated Toolbox replacement declared by the tool's UGS definition, if any</param>
	/// <param name="ToolboxMappingError">Why a declared Toolbox replacement was rejected, if it was</param>
	record class ParsedToolInfo(ToolId Id, Guid ToolGuid, string Name, string Description, bool Enabled, IReadOnlyList<string> DependencyNames, ToolMigrationEntry? ToolboxMapping = null, string? ToolboxMappingError = null);

	/// <summary>
	/// Update information parsed from <c>ugs tools -CheckAvailableUpdates</c> output.
	/// </summary>
	/// <param name="ToolGuid">Guid identifying the tool</param>
	/// <param name="Name">Display name</param>
	/// <param name="IsNewInstall">True if the tool is not installed, false if an update is available</param>
	record class ParsedToolUpdateInfo(Guid ToolGuid, string Name, bool IsNewInstall);

	/// <summary>
	/// Handles process-level interaction with the <c>ugs</c> CLI for tool discovery,
	/// installation, and update checking.
	/// </summary>
	class UnrealGameSyncInterop
	{
		readonly ILogger _logger;

		string? _ugsExe;

		internal static string DefaultUgsExe => ResolveDefaultUgsExe(OperatingSystem.IsWindows(), Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData));

		internal static string ResolveDefaultUgsExe(bool isWindows, string localAppData)
		{
			if (isWindows && !String.IsNullOrEmpty(localAppData))
			{
				// UGS Launcher owns this folder. A running Toolbox may predate its user PATH update.
				string installedExe = Path.Combine(localAppData, "UnrealGameSync", "Latest", "ugs.exe");
				if (File.Exists(installedExe))
				{
					return installedExe;
				}
			}
			return isWindows ? "ugs.exe" : "ugs";
		}

		/// <summary>
		/// Explicit executable override, or the installed UGS CLI with a platform PATH fallback.
		/// </summary>
		public string UgsExe
		{
			get => _ugsExe ?? DefaultUgsExe;
			set => _ugsExe = value;
		}

		internal virtual TimeSpan DiscoveryTimeout => TimeSpan.FromSeconds(15.0);

		public UnrealGameSyncInterop(ILogger<UnrealGameSyncInterop> logger)
		{
			_logger = logger;
		}

		/// <summary>
		/// Runs <c>ugs tools -List</c> and parses the output.
		/// </summary>
		public async Task<List<ParsedToolInfo>> ListToolsAsync(CancellationToken cancellationToken)
		{
			(int ExitCode, string Output, string ErrorOutput) result = await RunDiscoveryCommandAsync("tools -List", cancellationToken);
			if (result.ExitCode != 0)
			{
				throw new InvalidOperationException($"{UgsExe} tools -List failed with exit code {result.ExitCode}. {GetFailureDiagnostic(result.Output, result.ErrorOutput)}");
			}

			return ParseToolsListOutput(result.Output);
		}

		/// <summary>
		/// Runs <c>ugs tools -List -CheckAvailableUpdates</c> with one backend fetch and discovery deadline.
		/// </summary>
		public async Task<(List<ParsedToolInfo> Tools, List<ParsedToolUpdateInfo> Updates)> ListToolsAndUpdatesAsync(CancellationToken cancellationToken)
		{
			(int ExitCode, string Output, string ErrorOutput) result = await RunDiscoveryCommandAsync("tools -List -CheckAvailableUpdates", cancellationToken);
			if (result.ExitCode != 0)
			{
				_logger.LogWarning("ugs tools -List -CheckAvailableUpdates exited with code {ExitCode}.", result.ExitCode);
				throw new InvalidOperationException($"{UgsExe} tools -List -CheckAvailableUpdates failed with exit code {result.ExitCode}. {GetFailureDiagnostic(result.Output, result.ErrorOutput)}");
			}

			return (ParseToolsListOutput(result.Output), ParseCheckUpdatesOutput(result.Output));
		}

		async Task<(int ExitCode, string Output, string ErrorOutput)> RunDiscoveryCommandAsync(string arguments, CancellationToken cancellationToken)
		{
			using CancellationTokenSource timeoutSource = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
			timeoutSource.CancelAfter(DiscoveryTimeout);
			try
			{
				(int ExitCode, string Output, string ErrorOutput) result = await RunCommandAsync(arguments, timeoutSource.Token);
				// UGS can report backend failures on stdout while still exiting zero.
				foreach (string output in new[] { result.Output, result.ErrorOutput })
				{
					using StringReader reader = new StringReader(output);
					while (await reader.ReadLineAsync(timeoutSource.Token) is string line)
					{
						string message = line.Trim();
						if (s_backendFailurePrefixes.Any(prefix => message.StartsWith(prefix, StringComparison.Ordinal)))
						{
							throw new InvalidOperationException($"{UgsExe} {arguments} reported a backend failure (exit code {result.ExitCode}). {BoundDiagnostic(message)}");
						}
					}
				}
				return result;
			}
			catch (OperationCanceledException) when (!cancellationToken.IsCancellationRequested)
			{
				throw new TimeoutException($"{UgsExe} {arguments} did not finish within {DiscoveryTimeout.TotalSeconds} seconds.");
			}
		}

		/// <summary>Requires a fresh, unambiguous disabled row, not just a successful process exit.</summary>
		public async Task VerifyToolUninstalledAsync(Guid toolGuid, CancellationToken cancellationToken)
		{
			(int ExitCode, string Output, string ErrorOutput) result;
			try
			{
				result = await RunDiscoveryCommandAsync("tools -List", cancellationToken);
			}
			catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
			{
				throw;
			}
			catch (Exception exception)
			{
				throw new UnrealGameSyncCommandException("UGS removal could not be verified. Check the UGS connection and the log before retrying.", exception);
			}
			if (result.ExitCode != 0)
			{
				throw new UnrealGameSyncCommandException($"UGS removal verification failed with exit code {result.ExitCode}. {GetFailureDiagnostic(result.Output, result.ErrorOutput)}");
			}
			foreach (string output in new[] { result.Output, result.ErrorOutput })
			{
				using StringReader failures = new StringReader(output);
				while (await failures.ReadLineAsync(cancellationToken) is string line)
				{
					// Inventory rows are tab-separated and carry free-text descriptions, so they are never failure reports
					if (!line.Contains('\t', StringComparison.Ordinal) && GetReportedCommandFailure(line) is string failure)
					{
						throw new UnrealGameSyncCommandException($"UGS removal verification failed: {failure}");
					}
				}
			}
			int matches = 0;
			bool disabled = false;
			using StringReader reader = new StringReader(result.Output);
			while (await reader.ReadLineAsync(cancellationToken) is string line)
			{
				string[] columns = line.Split('\t');
				if (Guid.TryParse(columns[IdColumn].Trim(), out Guid id) && id == toolGuid)
				{
					matches++;
					disabled = columns.Length >= MinColumnsLegacyFormat && String.Equals(columns[EnabledColumn].Trim(), "False", StringComparison.OrdinalIgnoreCase);
				}
			}
			if (matches != 1 || !disabled)
			{
				throw new UnrealGameSyncCommandException("UGS did not confirm removal. The tool is still reported as installed, or its inventory result is missing or ambiguous. Repair or refresh its UGS state before retrying.");
			}
		}

		// `ugs tools -Uninstall` also updates every other enabled tool, so only failures of UGS as a whole or of this tool count
		internal static string? GetReportedUninstallFailure(string line, Guid toolGuid, string toolName)
		{
			string? failure = GetReportedCommandFailure(line);
			if (failure == null)
			{
				return null;
			}
			string message = line.Trim();
			bool concernsUgs = s_ugsWideFailurePrefixes.Any(prefix => message.StartsWith(prefix, StringComparison.Ordinal));
			// UGS installs each tool in Tools\<name>, and nested tool output starts with the tool name
			bool concernsTool = message.Contains(toolGuid.ToString(), StringComparison.OrdinalIgnoreCase) || message.StartsWith($"{toolName}>", StringComparison.OrdinalIgnoreCase)
				|| message.Contains($"\\Tools\\{toolName}\\", StringComparison.OrdinalIgnoreCase) || message.Contains($"/Tools/{toolName}/", StringComparison.OrdinalIgnoreCase);
			return concernsUgs || concernsTool ? failure : null;
		}

		// UGS catches these failures and can still exit zero. The first two lists are about UGS as a whole, the last about a single tool.
		static readonly string[] s_backendFailurePrefixes = { "Error while polling Perforce for available tools:", "Error while polling Horde for available tools:" };
		static readonly string[] s_ugsWideFailurePrefixes =
		[
			.. s_backendFailurePrefixes, "Unable to read previous tools list:", "Could not uninstall ", "Cannot uninstall ", "Could not retrieve user settings.",
		];
		static readonly string[] s_toolFailurePrefixes = { "Exception while removing tool ", "Exception while updating tool:", "Unable to delete directory ", "Unable to print " };

		internal static string? GetReportedCommandFailure(string line)
		{
			string message = line.Trim();
			// Nested tool output has a name prefix
			if (s_ugsWideFailurePrefixes.Concat(s_toolFailurePrefixes).Any(prefix => message.StartsWith(prefix, StringComparison.Ordinal)))
			{
				return BoundDiagnostic(message);
			}
			const string ExitMarker = "> Exit code ";
			int exitIndex = message.LastIndexOf(ExitMarker, StringComparison.Ordinal);
			if (exitIndex > 0 && Int32.TryParse(message[(exitIndex + ExitMarker.Length)..].TrimEnd(')'), out int exitCode) && exitCode != 0)
			{
				return BoundDiagnostic(message);
			}
			return null;
		}

		static string GetFailureDiagnostic(string output, string errorOutput)
		{
			// Stdout also contains tool inventory and progress. Only retain recognizable errors there.
			foreach ((string text, bool errorsOnly) in new[] { (errorOutput, false), (output, true) })
			{
				using StringReader reader = new StringReader(text);
				while (reader.ReadLine() is string line)
				{
					string message = line.Trim();
					if (message.Length > 0 && (!errorsOnly
						|| message.StartsWith("Error", StringComparison.OrdinalIgnoreCase)
						|| message.StartsWith("Exception", StringComparison.OrdinalIgnoreCase)
						|| message.StartsWith("Fatal", StringComparison.OrdinalIgnoreCase)
						|| message.StartsWith("Unhandled exception", StringComparison.OrdinalIgnoreCase)
						|| message.StartsWith("Perforce client error", StringComparison.OrdinalIgnoreCase)
						|| message.StartsWith("Could not", StringComparison.OrdinalIgnoreCase)))
					{
						return BoundDiagnostic(message);
					}
				}
			}
			return "No error diagnostic was reported.";
		}

		static string BoundDiagnostic(string message)
		{
			// Preserve ordinary authentication errors, but omit obvious assignments and quoted values.
			// This only recognizes common credential forms, not arbitrary secrets in command output.
			const string CredentialPattern = @"\b(?:authorization|password|p4passwd|p4ticket|access[_ -]?token|refresh[_ -]?token|client[_ -]?secret)\b(?:[""']?\s*[:=]|\s+[""'])|\bbearer\s+\S+";
			if (Regex.IsMatch(message, CredentialPattern, RegexOptions.IgnoreCase | RegexOptions.CultureInvariant))
			{
				return "[Diagnostic omitted because it may contain credentials.]";
			}
			const int MaxDiagnosticLength = 1024;
			return message.Length <= MaxDiagnosticLength ? message : message[..MaxDiagnosticLength] + " [truncated]";
		}

		internal virtual async Task<(int ExitCode, string Output, string ErrorOutput)> RunCommandAsync(string arguments, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			ProcessStartInfo startInfo = new ProcessStartInfo(UgsExe, arguments);
			startInfo.UseShellExecute = false;
			startInfo.CreateNoWindow = true;
			startInfo.RedirectStandardOutput = true;
			startInfo.RedirectStandardError = true;

			using Process process = StartProcess(startInfo);

			try
			{
				Task<string> outputTask = process.StandardOutput.ReadToEndAsync(cancellationToken);
				Task<string> errorOutputTask = process.StandardError.ReadToEndAsync(cancellationToken);
				await Task.WhenAll(outputTask, errorOutputTask);
				await process.WaitForExitAsync(cancellationToken);
				return (process.ExitCode, await outputTask, await errorOutputTask);
			}
			catch (OperationCanceledException)
			{
				if (!process.HasExited)
				{
					process.Kill(entireProcessTree: true);
					await process.WaitForExitAsync(CancellationToken.None);
				}
				throw;
			}
		}

		static Process StartProcess(ProcessStartInfo startInfo)
		{
			try
			{
				return Process.Start(startInfo) ?? throw new InvalidOperationException("Failed to start ugs process.");
			}
			catch (Win32Exception ex) when (ex.NativeErrorCode is 2 or 3)
			{
				throw new FileNotFoundException("UnrealGameSync CLI was not found. Install UnrealGameSync or restore its command-line executable.", startInfo.FileName, ex);
			}
		}

		/// <summary>
		/// Runs <c>ugs tools -Install={toolGuid} -Update</c> to install or update a tool.
		/// </summary>
		public async Task InstallToolAsync(Guid toolGuid, CancellationToken cancellationToken)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo(UgsExe, $"tools -Install={toolGuid} -Update");
			startInfo.UseShellExecute = false;
			startInfo.CreateNoWindow = true;

			using Process process = StartProcess(startInfo);
			await process.WaitForExitAsync(cancellationToken);
			if (process.ExitCode != 0)
			{
				throw new InvalidOperationException($"ugs tools install failed with exit code {process.ExitCode}");
			}
		}

		// Column indices for `ugs tools -List` output. Treated as a wire contract with the CLI;
		// keep these in sync with ToolsCommand.cs's printf format string.
		const int IdColumn = 0;
		const int NameColumn = 1;
		const int EnabledColumn = 2;
		const int DescriptionColumn = 3;
		const int DependenciesColumn = 4;
		// Optional trailing columns from the tool definition's Toolbox keys. Older UGS builds omit them.
		const int ToolboxToolIdColumn = 5;
		const int ToolboxSourceColumn = 6;
		const int ToolboxSourceDetailColumn = 7;
		const int MinColumnsLegacyFormat = 4;
		const int MinColumnsWithDependencies = 5;

		/// <summary>
		/// Parses the tabular output from <c>ugs tools -List</c>.
		/// Each data row is tab-delimited: <c>{Guid}\t{Name}\t{Enabled}\t{Description}</c>
		/// (legacy 4-column) or <c>{Guid}\t{Name}\t{Enabled}\t{Description}\t{DepName1,DepName2,...}</c>
		/// (5-column with comma-separated dependency names introduced alongside dep enforcement).
		/// Newer UGS builds may append <c>\t{ToolboxToolId}\t{ToolboxSource}\t{ToolboxSourceDetail}</c>
		/// from the tool definition. An empty tool ID means no Toolbox replacement is declared. Later columns are ignored.
		/// Tab is used as the delimiter so '|' may appear inside Name/Description without
		/// shifting columns.
		/// </summary>
		/// <remarks>
		/// Visibility is <c>internal</c> so unit tests can exercise the parser directly without
		/// spawning the <c>ugs</c> process. The format is a wire contract with the UGS CLI;
		/// regressions here silently break the dependency UI.
		/// </remarks>
		internal static List<ParsedToolInfo> ParseToolsListOutput(string output)
		{
			List<ParsedToolInfo> tools = new List<ParsedToolInfo>();

			foreach (string line in output.Split('\n'))
			{
				string[] parts = line.Split('\t');
				if (parts.Length < MinColumnsLegacyFormat)
				{
					continue;
				}

				string idStr = parts[IdColumn].Trim();
				string name = parts[NameColumn].Trim();
				string enabledStr = parts[EnabledColumn].Trim();
				string description = parts[DescriptionColumn].Trim();

				if (!Guid.TryParse(idStr, out Guid guid))
				{
					continue;
				}

				StringId sanitized = StringId.Sanitize(name);
				if (sanitized.IsEmpty)
				{
					continue;
				}
				ToolId toolId = new ToolId(sanitized);

				bool enabled = String.Equals(enabledStr, "True", StringComparison.OrdinalIgnoreCase);

				List<string> dependencyNames = new List<string>();
				if (parts.Length >= MinColumnsWithDependencies)
				{
					string depsStr = parts[DependenciesColumn].Trim();
					if (!String.IsNullOrEmpty(depsStr))
					{
						foreach (string depStr in depsStr.Split(','))
						{
							string trimmed = depStr.Trim();
							if (!String.IsNullOrEmpty(trimmed))
							{
								dependencyNames.Add(trimmed);
							}
						}
					}
				}

				(ToolMigrationEntry? mapping, string? mappingError) = ParseToolboxMapping(parts, toolId, name);
				tools.Add(new ParsedToolInfo(toolId, guid, name, description, enabled, dependencyNames, mapping, mappingError));
			}

			return tools;
		}

		static (ToolMigrationEntry? Mapping, string? Error) ParseToolboxMapping(string[] parts, ToolId ugsToolId, string name)
		{
			string Column(int index) => parts.Length > index ? parts[index].Trim() : String.Empty;

			string targetId = Column(ToolboxToolIdColumn);
			if (targetId.Length == 0)
			{
				return (null, null);
			}
			string source = Column(ToolboxSourceColumn);
			try
			{
				if (!StringId.TryParse(targetId, out StringId targetStringId, out string? idError))
				{
					throw new InvalidDataException($"Invalid Toolbox tool ID '{targetId}': {idError}");
				}
				// Exact names only. Enum parsing would also accept numbers and comma-combined values.
				ToolSourceKind kind = source.ToUpperInvariant() switch
				{
					"HORDE" => ToolSourceKind.Horde,
					"GITHUB" => ToolSourceKind.GitHub,
					"EXTERNAL" => ToolSourceKind.External,
					_ => throw new InvalidDataException($"Unknown Toolbox source '{source}'. Use Horde, GitHub, or External."),
				};
				string detail = Column(ToolboxSourceDetailColumn);
				ToolMigrationEntry mapping = new ToolMigrationEntry
				{
					UgsToolId = ugsToolId,
					TargetToolId = new ToolId(targetStringId),
					TargetSourceKind = kind,
					TargetSourceDetail = detail.Length > 0 ? detail : null,
					DisplayName = name,
				};
				return (mapping.Normalize(), null);
			}
			catch (InvalidDataException exception)
			{
				return (null, exception.Message);
			}
		}

		/// <summary>
		/// Parses the tabular output from <c>ugs tools -CheckAvailableUpdates</c>.
		/// Each data row is tab-delimited: <c>{Guid}\t{Name}\t{Status}</c>
		/// where Status is "Not installed" or "Update available".
		/// </summary>
		/// <remarks>
		/// Visibility is <c>internal</c> so unit tests can exercise the parser directly. See
		/// <see cref="ParseToolsListOutput"/> for the rationale.
		/// </remarks>
		internal static List<ParsedToolUpdateInfo> ParseCheckUpdatesOutput(string output)
		{
			List<ParsedToolUpdateInfo> results = new List<ParsedToolUpdateInfo>();

			foreach (string line in output.Split('\n'))
			{
				string[] parts = line.Split('\t');
				// Combined discovery also prints inventory rows, which have four or five columns.
				if (parts.Length != 3)
				{
					continue;
				}

				string idStr = parts[0].Trim();
				string name = parts[1].Trim();
				string status = parts[2].Trim();

				if (!Guid.TryParse(idStr, out Guid guid))
				{
					continue;
				}

				bool isNewInstall = String.Equals(status, "Not installed", StringComparison.OrdinalIgnoreCase);
				results.Add(new ParsedToolUpdateInfo(guid, name, isNewInstall));
			}

			return results;
		}
	}
}
