// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using Microsoft.Extensions.Logging;

#nullable enable

namespace UnrealToolbox
{
	/// <summary>
	/// Tool information parsed from <c>ugs tools -List</c> output.
	/// </summary>
	/// <param name="Id">ToolId derived from the tool name</param>
	/// <param name="ToolGuid">Guid identifying the tool in the ugs tools CLI</param>
	/// <param name="Name">Display name</param>
	/// <param name="Description">Description text</param>
	/// <param name="Enabled">Whether the tool is currently enabled/installed in UGS</param>
	record class ParsedToolInfo(ToolId Id, Guid ToolGuid, string Name, string Description, bool Enabled);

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

		// we rely on UGS CLI being added to the user path in ugs installation, but allow overriding the executable name or path if needed
		string _ugsExe = "ugs";

		/// <summary>
		/// Path to the UGS executable. Defaults to <c>"ugs"</c> (found via PATH).
		/// </summary>
		public string UgsExe
		{
			get => _ugsExe;
			set => _ugsExe = value;
		}

		public UnrealGameSyncInterop(ILogger<UnrealGameSyncInterop> logger)
		{
			_logger = logger;
		}

		/// <summary>
		/// Runs <c>ugs tools -List</c> and parses the output.
		/// </summary>
		public async Task<List<ParsedToolInfo>> ListToolsAsync(CancellationToken cancellationToken)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo(_ugsExe, "tools -List");
			startInfo.UseShellExecute = false;
			startInfo.CreateNoWindow = true;
			startInfo.RedirectStandardOutput = true;

			using Process? process = Process.Start(startInfo);
			if (process == null)
			{
				_logger.LogWarning("Failed to start ugs process.");
				return new List<ParsedToolInfo>();
			}

			string output = await process.StandardOutput.ReadToEndAsync(cancellationToken);
			await process.WaitForExitAsync(cancellationToken);

			if (process.ExitCode != 0)
			{
				_logger.LogWarning("ugs tools -List exited with code {ExitCode}.", process.ExitCode);
				return new List<ParsedToolInfo>();
			}

			return ParseToolsListOutput(output);
		}

		/// <summary>
		/// Runs <c>ugs tools -CheckAvailableUpdates</c> and parses the output.
		/// </summary>
		public async Task<List<ParsedToolUpdateInfo>> CheckAvailableUpdatesAsync(CancellationToken cancellationToken)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo(_ugsExe, "tools -CheckAvailableUpdates");
			startInfo.UseShellExecute = false;
			startInfo.CreateNoWindow = true;
			startInfo.RedirectStandardOutput = true;

			using Process? process = Process.Start(startInfo);
			if (process == null)
			{
				_logger.LogWarning("Failed to start ugs process for -CheckAvailableUpdates.");
				return new List<ParsedToolUpdateInfo>();
			}

			string output = await process.StandardOutput.ReadToEndAsync(cancellationToken);
			await process.WaitForExitAsync(cancellationToken);

			if (process.ExitCode != 0)
			{
				_logger.LogWarning("ugs tools -CheckAvailableUpdates exited with code {ExitCode}.", process.ExitCode);
				return new List<ParsedToolUpdateInfo>();
			}

			return ParseCheckUpdatesOutput(output);
		}

		/// <summary>
		/// Runs <c>ugs tools -Install={toolGuid} -Update</c> to install or update a tool.
		/// </summary>
		public async Task InstallToolAsync(Guid toolGuid, CancellationToken cancellationToken)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo(_ugsExe, $"tools -Install={toolGuid} -Update");
			startInfo.UseShellExecute = false;
			startInfo.CreateNoWindow = true;

			using Process? process = Process.Start(startInfo);
			if (process != null)
			{
				await process.WaitForExitAsync(cancellationToken);
				if (process.ExitCode != 0)
				{
					throw new InvalidOperationException($"ugs tools install failed with exit code {process.ExitCode}");
				}
			}
		}

		/// <summary>
		/// Parses the tabular output from <c>ugs tools -List</c>.
		/// Each data row has the format: <c>  {Guid} | {Name} | {Enabled} | {Description}</c>
		/// </summary>
		static List<ParsedToolInfo> ParseToolsListOutput(string output)
		{
			List<ParsedToolInfo> tools = new List<ParsedToolInfo>();

			foreach (string line in output.Split('\n'))
			{
				string[] parts = line.Split('|');
				if (parts.Length < 4)
				{
					continue;
				}

				string idStr = parts[0].Trim();
				string name = parts[1].Trim();
				string enabledStr = parts[2].Trim();
				string description = parts[3].Trim();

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

				tools.Add(new ParsedToolInfo(toolId, guid, name, description, enabled));
			}

			return tools;
		}

		/// <summary>
		/// Parses the tabular output from <c>ugs tools -CheckAvailableUpdates</c>.
		/// Each data row has the format: <c>  {Guid} | {Name} | {Status}</c>
		/// where Status is "Not installed" or "Update available".
		/// </summary>
		static List<ParsedToolUpdateInfo> ParseCheckUpdatesOutput(string output)
		{
			List<ParsedToolUpdateInfo> results = new List<ParsedToolUpdateInfo>();

			foreach (string line in output.Split('\n'))
			{
				string[] parts = line.Split('|');
				if (parts.Length < 3)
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
