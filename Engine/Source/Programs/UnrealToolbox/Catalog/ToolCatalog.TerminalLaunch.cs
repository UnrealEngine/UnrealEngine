// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	internal sealed record TerminalLaunchResult(bool Accepted, string? Error);

	partial class ToolCatalog
	{
		internal static string ResolveTerminalWorkingDirectory(ToolCommand command, string deploymentDirectory, string? selectedDirectory)
		{
			string directory = !String.IsNullOrEmpty(command.WorkingDirectory)
				? ToolCommand.ResolveWorkingDirectory(deploymentDirectory, command.WorkingDirectory)
				: selectedDirectory ?? Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
			if (String.IsNullOrEmpty(directory) || directory.Contains('\0', StringComparison.Ordinal) || !Path.IsPathFullyQualified(directory) || !Directory.Exists(directory))
			{
				throw new ArgumentException("The selected working directory must be an existing, fully qualified folder.");
			}
			return Path.GetFullPath(directory);
		}

		internal static DetachedLaunch CreateTerminalLaunch(ToolCommand command, string deploymentDirectory, string? selectedDirectory, IReadOnlyList<string> additionalArguments, string toolboxDirectory, bool requestedByMcp = false, ILogger? logger = null, string? title = null, string? codexNpmPackageRoot = null, string closeKey = "ctrl-c", string? nodeEntrypoint = null)
		{
			if (!OperatingSystem.IsWindows() && !OperatingSystem.IsMacOS())
			{
				throw new PlatformNotSupportedException("Run in terminal is currently available only on Windows and macOS.");
			}
			if (command.Children != null || String.IsNullOrEmpty(command.FileName) || command.FileName.Contains('\0', StringComparison.Ordinal))
			{
				throw new ArgumentException("A terminal launch requires a usable command leaf.");
			}
			string directory = ResolveTerminalWorkingDirectory(command, deploymentDirectory, selectedDirectory);
			string executable = ToolCommand.ResolveExistingExecutable(deploymentDirectory, directory, command.FileName)
				?? throw new FileNotFoundException("The native executable could not be found. Check the tool installation.");
			string[] commandArguments = (command.Arguments ?? Enumerable.Empty<string>()).Concat(additionalArguments).ToArray();
			// The helper starts the resolved executable, so the msiexec rule is applied to it here.
			ThrowIfCommandRunsMsiexec(command.FileName, executable, commandArguments, requestedByMcp, logger: logger);
			TerminalLaunchCommand launch = new TerminalLaunchCommand(executable, directory, commandArguments)
			{
				Title = !String.IsNullOrWhiteSpace(title) && title.Length <= 256 && !title.Any(Char.IsControl) ? title : null,
				CodexNpmPackageRoot = codexNpmPackageRoot,
				CloseKey = closeKey,
				NodeEntrypoint = nodeEntrypoint,
			};
			IReadOnlyList<string> arguments = launch.ToHelperArguments();
			string helper = Path.Combine(toolboxDirectory, "cli", "UnrealToolbox.Cli" + (OperatingSystem.IsWindows() ? ".exe" : String.Empty));
			if (!Path.IsPathFullyQualified(helper) || !File.Exists(helper))
			{
				throw new FileNotFoundException("The bundled terminal helper is missing. Repair or update Toolbox.");
			}
			if (OperatingSystem.IsMacOS())
			{
				return CreateMacTerminalLaunch(helper, directory, arguments);
			}
			// The child cwd travels as data. A cwd race must not prevent the helper from
			// opening a console in which to explain why the native command could not start.
			return new DetachedLaunch(helper, arguments, new DirectoryReference(toolboxDirectory));
		}

		internal static DetachedLaunch CreateMacTerminalLaunch(string executable, string directory, IReadOnlyList<string> arguments, string? codexNpmPackageRoot = null)
		{
			static string Quote(string value)
			{
				if (value == null || value.Contains('\0', StringComparison.Ordinal))
				{
					throw new ArgumentException("Terminal paths and arguments cannot contain null entries or NUL characters.");
				}
				return "'" + value.Replace("'", "'\"'\"'", StringComparison.Ordinal) + "'";
			}
			IEnumerable<string> command = new[] { executable }.Concat(arguments);
			if (codexNpmPackageRoot != null)
			{
				command = new[] { "/usr/bin/env", "-u", "CODEX_MANAGED_BY_BUN", "-u", "CODEX_MANAGED_BY_PNPM", "-u", "CODEX_MANAGED_BY_VITE_PLUS", "CODEX_MANAGED_BY_NPM=1", "CODEX_MANAGED_PACKAGE_ROOT=" + codexNpmPackageRoot,
					"/bin/sh", "-c", "exec \"$@\"", "--" }.Concat(command);
			}
			string shellCommand = "cd " + Quote(directory) + " && " + String.Join(" ", command.Select(Quote));
			// Command data travels in argv, outside the fixed AppleScript source.
			const string Script = "on run argv\n tell application id \"com.apple.Terminal\"\n  activate\n  do script (item 1 of argv)\n end tell\nend run";
			return new DetachedLaunch("/usr/bin/osascript", new[] { "-e", Script, "--", shellCommand }, new DirectoryReference(directory));
		}
	}
}
