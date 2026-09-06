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

		public ToolExtensionProcessRunner(ILogger<ToolExtensionProcessRunner> logger)
		{
			_logger = logger;
		}

		public async Task<ToolExtensionProcessResult> RunAsync(string fileName, IReadOnlyList<string> arguments, CancellationToken cancellationToken)
		{
			using Process process = new Process();
			process.StartInfo = new ProcessStartInfo
			{
				FileName = fileName,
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
