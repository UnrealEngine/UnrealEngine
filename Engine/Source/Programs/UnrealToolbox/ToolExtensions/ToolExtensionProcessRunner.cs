// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.Globalization;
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

	/// <summary>Settings applied only to a child process.</summary>
	sealed record class ToolExtensionProcessOptions
	{
		public string? WorkingDirectory { get; init; }
		public IReadOnlyDictionary<string, string?> Environment { get; init; } = new Dictionary<string, string?>();
		public bool UseNativeBatchArgumentQuoting { get; init; }
		public IReadOnlyList<KeyValuePair<string, string>> GitConfiguration { get; init; } = Array.Empty<KeyValuePair<string, string>>();
		public IReadOnlyList<string> SensitiveValues { get; init; } = Array.Empty<string>();
	}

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

		/// <summary>Runs a command with isolated child settings.</summary>
		Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, ToolExtensionProcessOptions options, CancellationToken cancellationToken)
			=> throw new NotSupportedException("This process runner does not support child process settings.");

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

		public Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, bool useNativeBatchArgumentQuoting, CancellationToken cancellationToken)
			=> RunAsync(fileName, arguments, new ToolExtensionProcessOptions { UseNativeBatchArgumentQuoting = useNativeBatchArgumentQuoting }, cancellationToken);

		public async Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, ToolExtensionProcessOptions options, CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			fileName = fileName.Trim().Trim('"');
			string? executable = ResolveExecutable(fileName, out bool skippedPosixScript);
			if (executable == null)
			{
				fileName = Environment.ExpandEnvironmentVariables(fileName);
				executable = ResolveExecutable(fileName, out bool skippedExpandedPosixScript);
				skippedPosixScript |= skippedExpandedPosixScript;
			}
			if (executable == null && (IsClaudeCommand(fileName) || skippedPosixScript))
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
			ApplyOptions(process.StartInfo, options);
			foreach (string argument in arguments)
			{
				process.StartInfo.ArgumentList.Add(argument);
			}
			string? commandError = ConfigureWindowsBatchCommand(process.StartInfo, arguments, options.UseNativeBatchArgumentQuoting);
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
				return new ToolExtensionProcessResult(process.ExitCode, true, null, Redact(await outputTask, options), Redact(await errorTask, options));
			}
			catch (OperationCanceledException)
			{
				await KillProcessAsync(process);
				throw;
			}
		}

		internal static void ApplyOptions(ProcessStartInfo startInfo, ToolExtensionProcessOptions options)
		{
			if (!String.IsNullOrWhiteSpace(options.WorkingDirectory))
			{
				startInfo.WorkingDirectory = options.WorkingDirectory;
			}
			foreach (KeyValuePair<string, string?> variable in options.Environment)
			{
				if (variable.Value == null)
				{
					startInfo.Environment.Remove(variable.Key);
				}
				else
				{
					startInfo.Environment[variable.Key] = variable.Value;
				}
			}
			if (options.GitConfiguration.Count > 0)
			{
				int count = 0;
				if (startInfo.Environment.TryGetValue("GIT_CONFIG_COUNT", out string? inheritedCount)
					&& (!Int32.TryParse(inheritedCount, NumberStyles.None, CultureInfo.InvariantCulture, out count)
						|| count > Int32.MaxValue - options.GitConfiguration.Count))
				{
					throw new InvalidDataException("Inherited Git command configuration has an invalid count.");
				}
				foreach (KeyValuePair<string, string> entry in options.GitConfiguration)
				{
					string index = count.ToString(CultureInfo.InvariantCulture);
					startInfo.Environment["GIT_CONFIG_KEY_" + index] = entry.Key;
					startInfo.Environment["GIT_CONFIG_VALUE_" + index] = entry.Value;
					count++;
				}
				startInfo.Environment["GIT_CONFIG_COUNT"] = count.ToString(CultureInfo.InvariantCulture);
			}
		}

		static string Redact(string output, ToolExtensionProcessOptions options)
		{
			foreach (string value in options.SensitiveValues)
			{
				if (!String.IsNullOrEmpty(value))
				{
					output = output.Replace(value, "[redacted]", StringComparison.Ordinal);
				}
			}
			return output;
		}

		string? ResolveExecutable(string fileName, out bool skippedPosixScript, bool includeBatchExtensions = false)
		{
			bool isClaudeCommand = IsClaudeCommand(fileName);
			string? executable = _resolveExecutable(new[] { OperatingSystem.IsWindows() && isClaudeCommand ? "claude.exe" : fileName });
			skippedPosixScript = OperatingSystem.IsWindows() && executable != null
				&& String.IsNullOrEmpty(Path.GetExtension(executable)) && IsPosixScript(executable);
			if (skippedPosixScript)
			{
				executable = _resolveExecutable(new[] { $"{fileName}.exe" });
			}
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

		bool IsPosixScript(string fileName)
		{
			try
			{
				using FileStream stream = File.OpenRead(fileName);
				return stream.ReadByte() == '#' && stream.ReadByte() == '!';
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException)
			{
				_logger.LogDebug(ex, "Unable to inspect Tool Extension command {FileName}", fileName);
				return false;
			}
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
			string? executable = ResolveExecutable(command, out _, includeBatchExtensions: true);
			if (executable == null)
			{
				command = Environment.ExpandEnvironmentVariables(command);
				executable = ResolveExecutable(command, out _, includeBatchExtensions: true);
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
