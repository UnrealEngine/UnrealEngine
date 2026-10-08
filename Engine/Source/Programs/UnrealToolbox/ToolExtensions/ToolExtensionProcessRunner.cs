// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using System.Diagnostics;
using System.Text;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Process result for Tool Extension provider commands.
	/// </summary>
	/// <param name="ExitCode">Process exit code, or -1 when the process did not start</param>
	/// <param name="Started">Whether the process was started</param>
	/// <param name="StartErrorMessage">Start failure message, if any</param>
	/// <param name="StandardOutput">Captured stdout</param>
	/// <param name="StandardError">Captured stderr</param>
	public record class ToolExtensionProcessResult(int ExitCode, bool Started, string? StartErrorMessage, string StandardOutput = "", string StandardError = "");

	/// <summary>
	/// Process runner seam for Tool Extension providers.
	/// </summary>
	interface IToolExtensionProcessRunner
	{
		/// <summary>
		/// Runs a process and waits for completion.
		/// </summary>
		Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken);

		/// <summary>
		/// Runs a batch host with native argument quoting when it forwards arguments to an executable.
		/// </summary>
		Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, bool useNativeBatchArgumentQuoting, CancellationToken cancellationToken)
			=> RunAsync(fileName, arguments, cancellationToken);

		/// <summary>
		/// Opens a setup URL.
		/// </summary>
		Task<ToolExtensionProcessResult> OpenUrlAsync(string url, CancellationToken cancellationToken);
	}

	/// <summary>
	/// Default process runner for Tool Extension providers.
	/// </summary>
	class ToolExtensionProcessRunner : IToolExtensionProcessRunner
	{
		readonly ILogger _logger;
		readonly Func<IReadOnlyList<string>, string?> _resolveExecutable;
		readonly string _userProfileDirectory;
		const string BatchCommandEnvironmentVariable = "UNREAL_TOOLBOX_EXTENSION_COMMAND";
		static readonly char[] s_commandShellMetacharacters = { '"', '%', '!', '^', '&', '|', '<', '>', '(', ')', '\r', '\n' };

		public ToolExtensionProcessRunner(ILogger<ToolExtensionProcessRunner> logger)
			: this(logger, fileNames => ToolCommand.ResolveExistingExecutable(AppContext.BaseDirectory, Environment.CurrentDirectory, fileNames), Environment.GetFolderPath(Environment.SpecialFolder.UserProfile))
		{
		}

		internal ToolExtensionProcessRunner(ILogger<ToolExtensionProcessRunner> logger, Func<IReadOnlyList<string>, string?> resolveExecutable, string userProfileDirectory)
		{
			_logger = logger;
			_resolveExecutable = resolveExecutable;
			_userProfileDirectory = userProfileDirectory;
		}

		public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken)
			=> RunAsync(fileName, arguments, false, cancellationToken);

		public async Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, bool useNativeBatchArgumentQuoting, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			fileName = fileName.Trim().Trim('"');
			string? executable = ResolveExecutable(fileName);
			if (executable == null)
			{
				fileName = Environment.ExpandEnvironmentVariables(fileName);
				executable = ResolveExecutable(fileName);
			}
			if (executable == null && IsClaudeCommand(fileName))
			{
				return new ToolExtensionProcessResult(-1, false, $"Host command {fileName} was not found.");
			}
			using Process process = new Process();
			process.StartInfo = new ProcessStartInfo
			{
				FileName = executable ?? fileName,
				CreateNoWindow = true,
				UseShellExecute = false,
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				StandardOutputEncoding = Encoding.UTF8,
				StandardErrorEncoding = Encoding.UTF8,
			};
			foreach (string argument in arguments)
			{
				process.StartInfo.ArgumentList.Add(argument);
			}
			string? commandError = ConfigureWindowsBatchCommand(process.StartInfo, arguments, useNativeBatchArgumentQuoting);
			if (commandError != null)
			{
				return new ToolExtensionProcessResult(-1, false, commandError);
			}

			try
			{
				if (!process.Start())
				{
					return new ToolExtensionProcessResult(-1, false, "Process failed to start.");
				}
			}
			catch (Exception ex) when (ex is Win32Exception || ex is InvalidOperationException)
			{
				_logger.LogWarning(ex, "Failed to start Tool Extension command {FileName}: {Message}", fileName, ex.Message);
				return new ToolExtensionProcessResult(-1, false, ex.Message);
			}

			try
			{
				Task<string> outputTask = process.StandardOutput.ReadToEndAsync(cancellationToken);
				Task<string> errorTask = process.StandardError.ReadToEndAsync(cancellationToken);
				await process.WaitForExitAsync(cancellationToken);
				return new ToolExtensionProcessResult(process.ExitCode, true, null, await outputTask, await errorTask);
			}
			catch (OperationCanceledException)
			{
				await KillProcessAsync(process);
				throw;
			}
		}

		string? ResolveExecutable(string fileName, bool includeBatchExtensions = false)
		{
			bool isClaudeCommand = IsClaudeCommand(fileName);
			string? executable = _resolveExecutable(new[] { OperatingSystem.IsWindows() && isClaudeCommand ? "claude.exe" : fileName });
			if (executable != null)
			{
				return executable;
			}
			if (isClaudeCommand && !String.IsNullOrEmpty(_userProfileDirectory))
			{
				string nativeExecutable = Path.Combine(_userProfileDirectory, ".local", "bin", OperatingSystem.IsWindows() ? "claude.exe" : "claude");
				if (File.Exists(nativeExecutable))
				{
					return nativeExecutable;
				}
			}
			if (includeBatchExtensions && String.IsNullOrEmpty(Path.GetExtension(fileName)))
			{
				return _resolveExecutable(new[] { $"{fileName}.bat", $"{fileName}.cmd" });
			}
			return null;
		}

		static bool IsClaudeCommand(string fileName)
			=> fileName.Equals("claude", StringComparison.OrdinalIgnoreCase) || fileName.Equals("claude.exe", StringComparison.OrdinalIgnoreCase);

		string? ConfigureWindowsBatchCommand(ProcessStartInfo startInfo, IReadOnlyList<string> arguments, bool useNativeBatchArgumentQuoting)
		{
			if (!OperatingSystem.IsWindows())
			{
				return null;
			}
			string shellName = Path.GetFileName(startInfo.FileName);
			if (!shellName.Equals("cmd", StringComparison.OrdinalIgnoreCase) && !shellName.Equals("cmd.exe", StringComparison.OrdinalIgnoreCase))
			{
				return null;
			}
			int commandIndex = 0;
			List<string> prefixArguments = new List<string>();
			string? inlineCommand = null;
			while (commandIndex < arguments.Count)
			{
				string argument = arguments[commandIndex];
				int selectorIndex = -1;
				for (int index = 0; index + 1 < argument.Length; index++)
				{
					if (argument[index] == '/' && Char.ToUpperInvariant(argument[index + 1]) is 'C' or 'R' or 'K')
					{
						selectorIndex = index;
						break;
					}
				}
				if (selectorIndex >= 0)
				{
					if (Char.ToUpperInvariant(argument[selectorIndex + 1]) == 'K')
					{
						return "Command prefix arguments contain a keep-open selector that is unsafe for cmd.exe.";
					}
					if (selectorIndex > 0)
					{
						prefixArguments.Add(argument[..selectorIndex]);
					}
					inlineCommand = argument[(selectorIndex + 2)..];
					if (inlineCommand.Length == 0)
					{
						commandIndex++;
					}
					break;
				}
				prefixArguments.Add(argument);
				commandIndex++;
			}
			if (commandIndex >= arguments.Count)
			{
				return null;
			}
			if (prefixArguments.Any(argument => ContainsCommandShellMetacharacter(argument) || argument.Any(Char.IsWhiteSpace)))
			{
				return "Command prefix arguments contain characters or whitespace that are unsafe for cmd.exe.";
			}
			if (arguments.Skip(commandIndex + 1).Any(ContainsCommandShellMetacharacter))
			{
				return "Command arguments contain characters that are unsafe for cmd.exe.";
			}
			string command = (String.IsNullOrEmpty(inlineCommand) ? arguments[commandIndex] : inlineCommand).Trim().Trim('"');
			string? executable = ResolveExecutable(command, includeBatchExtensions: true);
			if (executable == null)
			{
				command = Environment.ExpandEnvironmentVariables(command);
				executable = ResolveExecutable(command, includeBatchExtensions: true);
			}
			string extension = Path.GetExtension(executable ?? command);
			bool isBatchCommand = extension.Equals(".cmd", StringComparison.OrdinalIgnoreCase) || extension.Equals(".bat", StringComparison.OrdinalIgnoreCase);
			if (!isBatchCommand && executable == null)
			{
				if (inlineCommand != null && (ContainsCommandShellMetacharacter(inlineCommand) || inlineCommand.Any(Char.IsWhiteSpace)))
				{
					return "Command prefix arguments contain characters that are unsafe for cmd.exe.";
				}
				return null;
			}
			if (executable == null)
			{
				return $"Host command {command} was not found.";
			}

			// Expand the resolved path once inside quotes, keeping literal percent signs and shell punctuation intact.
			startInfo.Environment[BatchCommandEnvironmentVariable] = executable;
			startInfo.ArgumentList.Clear();
			StringBuilder commandArguments = new StringBuilder();
			foreach (string argument in arguments.Skip(commandIndex + 1))
			{
				commandArguments.Append(" \"");
				commandArguments.Append(argument);
				if (!isBatchCommand || useNativeBatchArgumentQuoting)
				{
					commandArguments.Append('\\', argument.Length - argument.TrimEnd('\\').Length);
				}
				commandArguments.Append('"');
			}
			startInfo.Arguments = $"{String.Join(' ', prefixArguments)} /s /v:off /c \"\"%{BatchCommandEnvironmentVariable}%\"{commandArguments}\"";
			return null;
		}

		internal static bool ContainsCommandShellMetacharacter(string argument)
			=> argument.IndexOfAny(s_commandShellMetacharacters) >= 0;

		public Task<ToolExtensionProcessResult> OpenUrlAsync(string url, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();

			try
			{
				Process? process = Process.Start(new ProcessStartInfo(url) { UseShellExecute = true });
				process?.Dispose();
				return Task.FromResult(new ToolExtensionProcessResult(0, true, null));
			}
			catch (Exception ex) when (ex is Win32Exception || ex is InvalidOperationException)
			{
				_logger.LogWarning(ex, "Failed to open Tool Extension setup URL {Url}: {Message}", url, ex.Message);
				return Task.FromResult(new ToolExtensionProcessResult(-1, false, ex.Message));
			}
		}

		async Task KillProcessAsync(Process process)
		{
			try
			{
				if (!process.HasExited)
				{
					process.Kill(entireProcessTree: true);
					await process.WaitForExitAsync(CancellationToken.None);
				}
			}
			catch (Exception ex) when (ex is Win32Exception || ex is InvalidOperationException)
			{
				_logger.LogWarning(ex, "Failed to kill cancelled Tool Extension command: {Message}", ex.Message);
			}
		}
	}
}
