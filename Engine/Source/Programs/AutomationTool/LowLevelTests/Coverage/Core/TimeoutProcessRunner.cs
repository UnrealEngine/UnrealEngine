// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace LowLevelTests.Coverage.Core
{
	/// <summary>
	/// Runs an external process under a hard timeout without letting its stdout/stderr reach the console -
	/// on Horde, megabytes of spew in the step log makes it unopenable. Only start/end and periodic
	/// "still running" messages are logged; process output goes to a file only.
	/// </summary>
	internal static class TimeoutProcessRunner
	{
		/// <summary>Default timeout for a build (UBT) invocation.</summary>
		public const int DefaultBuildTimeoutMinutes = 30;

		/// <summary>Default timeout for a test-run (RunLowLevelTests) invocation.</summary>
		public const int DefaultTestTimeoutMinutes = 20;

		/// <summary>Default timeout for each llvm-* tool invocation.</summary>
		public const int DefaultToolTimeoutMinutes = 15;

		private const int StatusIntervalMinutes = 5;

		public readonly struct RunResult
		{
			public readonly int ExitCode;
			public readonly bool TimedOut;

			public RunResult(int ExitCode, bool TimedOut)
			{
				this.ExitCode = ExitCode;
				this.TimedOut = TimedOut;
			}

			public bool Succeeded => !TimedOut && ExitCode == 0;
		}

		/// <summary>
		/// Runs App with Args, writing combined stdout+stderr to LogFilePath (overwritten), never to the console.
		/// Kills the process tree if still running after TimeoutMinutes.
		/// </summary>
		public static RunResult Run(string App, string Args, string LogFilePath, int TimeoutMinutes, string OperationName,
			ILogger Logger, Dictionary<string, string> EnvironmentVariables = null, string WorkingDir = null)
		{
			Logger.LogInformation("Starting {OperationName} (timeout {TimeoutMinutes}m)...", OperationName, TimeoutMinutes);

			string LogDir = Path.GetDirectoryName(LogFilePath);
			if (!string.IsNullOrEmpty(LogDir))
			{
				Directory.CreateDirectory(LogDir);
			}

			using Process Proc = new Process
			{
				StartInfo = new ProcessStartInfo
				{
					FileName = App,
					Arguments = Args,
					RedirectStandardOutput = true,
					RedirectStandardError = true,
					UseShellExecute = false,
					CreateNoWindow = true,
					WorkingDirectory = WorkingDir ?? string.Empty,
				},
				EnableRaisingEvents = false,
			};

			if (EnvironmentVariables != null)
			{
				foreach (KeyValuePair<string, string> Entry in EnvironmentVariables)
				{
					Proc.StartInfo.Environment[Entry.Key] = Entry.Value;
				}
			}

			using FileStream LogStream = new FileStream(LogFilePath, FileMode.Create, FileAccess.Write, FileShare.Read);
			using StreamWriter LogWriter = new StreamWriter(LogStream) { AutoFlush = true };
			object WriteLock = new object();

			void WriteLine(string Line)
			{
				if (Line == null)
				{
					return;
				}
				lock (WriteLock)
				{
					LogWriter.WriteLine(Line);
				}
			}

			Proc.OutputDataReceived += (Sender, E) => WriteLine(E.Data);
			Proc.ErrorDataReceived += (Sender, E) => WriteLine(E.Data);

			Stopwatch Timer = Stopwatch.StartNew();
			Proc.Start();
			Proc.BeginOutputReadLine();
			Proc.BeginErrorReadLine();

			bool TimedOut = !WaitWithTimeout(Proc, TimeoutMinutes, OperationName, Logger);
			Timer.Stop();

			int ExitCode = TimedOut ? -1 : Proc.ExitCode;
			Logger.LogInformation("Finished {OperationName} in {Elapsed} (exit code {ExitCode}{TimedOutSuffix}). Log: {LogFilePath}",
				OperationName, FormatElapsed(Timer.Elapsed), ExitCode, TimedOut ? ", timed out" : "", LogFilePath);

			return new RunResult(ExitCode, TimedOut);
		}

		/// <summary>
		/// Like <see cref="Run"/>, but also captures stdout into the result for callers parsing a tool's output.
		/// StdInput, if given, is written to the process's stdin and the pipe is closed. OnStdOutLine, if given,
		/// streams stdout to it instead of buffering it into CaptureResult.Output.
		/// </summary>
		public static CaptureResult RunCaptureOutput(string App, string Args, string LogFilePath, int TimeoutMinutes, string OperationName,
			ILogger Logger, string StdInput = null, Dictionary<string, string> EnvironmentVariables = null, string WorkingDir = null,
			Action<string> OnStdOutLine = null)
		{
			Logger.LogInformation("Starting {OperationName} (timeout {TimeoutMinutes}m)...", OperationName, TimeoutMinutes);

			string LogDir = Path.GetDirectoryName(LogFilePath);
			if (!string.IsNullOrEmpty(LogDir))
			{
				Directory.CreateDirectory(LogDir);
			}

			using Process Proc = new Process
			{
				StartInfo = new ProcessStartInfo
				{
					FileName = App,
					Arguments = Args,
					RedirectStandardOutput = true,
					RedirectStandardError = true,
					RedirectStandardInput = StdInput != null,
					UseShellExecute = false,
					CreateNoWindow = true,
					WorkingDirectory = WorkingDir ?? string.Empty,
				},
				EnableRaisingEvents = false,
			};

			if (EnvironmentVariables != null)
			{
				foreach (KeyValuePair<string, string> Entry in EnvironmentVariables)
				{
					Proc.StartInfo.Environment[Entry.Key] = Entry.Value;
				}
			}

			using FileStream LogStream = new FileStream(LogFilePath, FileMode.Create, FileAccess.Write, FileShare.Read);
			using StreamWriter LogWriter = new StreamWriter(LogStream) { AutoFlush = true };
			System.Text.StringBuilder CapturedStdOut = OnStdOutLine == null ? new System.Text.StringBuilder() : null;
			object WriteLock = new object();

			Proc.OutputDataReceived += (Sender, E) =>
			{
				if (E.Data == null)
				{
					return;
				}
				lock (WriteLock)
				{
					LogWriter.WriteLine(E.Data);
					if (OnStdOutLine != null)
					{
						OnStdOutLine(E.Data);
					}
					else
					{
						CapturedStdOut.AppendLine(E.Data);
					}
				}
			};
			Proc.ErrorDataReceived += (Sender, E) =>
			{
				if (E.Data == null)
				{
					return;
				}
				lock (WriteLock)
				{
					LogWriter.WriteLine(E.Data);
				}
			};

			Stopwatch Timer = Stopwatch.StartNew();
			Proc.Start();
			Proc.BeginOutputReadLine();
			Proc.BeginErrorReadLine();

			if (StdInput != null)
			{
				try
				{
					Proc.StandardInput.Write(StdInput);
					Proc.StandardInput.Close();
				}
				catch (IOException Ex)
				{
					Logger.LogWarning("{OperationName}'s stdin pipe closed early: {Message}", OperationName, Ex.ToString());
				}
			}

			bool TimedOut = !WaitWithTimeout(Proc, TimeoutMinutes, OperationName, Logger);
			Timer.Stop();

			int ExitCode = TimedOut ? -1 : Proc.ExitCode;
			Logger.LogInformation("Finished {OperationName} in {Elapsed} (exit code {ExitCode}{TimedOutSuffix}). Log: {LogFilePath}",
				OperationName, FormatElapsed(Timer.Elapsed), ExitCode, TimedOut ? ", timed out" : "", LogFilePath);

			// Locked as defense in depth against ToString() racing a still-in-flight AppendLine() (see
			// WaitWithTimeout's WaitForExit() note below).
			string CapturedOutput;
			lock (WriteLock)
			{
				CapturedOutput = CapturedStdOut?.ToString();
			}
			return new CaptureResult(ExitCode, TimedOut, CapturedOutput);
		}

		public readonly struct CaptureResult
		{
			public readonly int ExitCode;
			public readonly bool TimedOut;
			public readonly string Output;

			public CaptureResult(int ExitCode, bool TimedOut, string Output)
			{
				this.ExitCode = ExitCode;
				this.TimedOut = TimedOut;
				this.Output = Output;
			}

			public bool Succeeded => !TimedOut && ExitCode == 0;
		}

		/// <summary>
		/// Like <see cref="Run"/>, but for tools whose stdout IS the wanted result (e.g. "llvm-cov export"
		/// producing an lcov file): stdout streams directly to OutputPath as produced, stderr goes to
		/// LogFilePath, neither reaches the console.
		/// </summary>
		public static RunResult RunStreamOutputToFile(string App, string Args, string OutputPath, string LogFilePath,
			int TimeoutMinutes, string OperationName, ILogger Logger, string WorkingDir = null)
		{
			Logger.LogInformation("Starting {OperationName} (timeout {TimeoutMinutes}m)...", OperationName, TimeoutMinutes);

			foreach (string Path in new[] { OutputPath, LogFilePath })
			{
				string Dir = System.IO.Path.GetDirectoryName(Path);
				if (!string.IsNullOrEmpty(Dir))
				{
					Directory.CreateDirectory(Dir);
				}
			}

			using Process Proc = new Process
			{
				StartInfo = new ProcessStartInfo
				{
					FileName = App,
					Arguments = Args,
					RedirectStandardOutput = true,
					RedirectStandardError = true,
					UseShellExecute = false,
					CreateNoWindow = true,
					WorkingDirectory = WorkingDir ?? string.Empty,
				},
				EnableRaisingEvents = false,
			};

			Stopwatch Timer = Stopwatch.StartNew();
			Proc.Start();

			using FileStream OutputFileStream = new FileStream(OutputPath, FileMode.Create, FileAccess.Write);
			using FileStream LogFileStream = new FileStream(LogFilePath, FileMode.Create, FileAccess.Write, FileShare.Read);
			using StreamWriter LogWriter = new StreamWriter(LogFileStream) { AutoFlush = true };

			Task CopyStdOutTask = Proc.StandardOutput.BaseStream.CopyToAsync(OutputFileStream);
			Task CopyStdErrTask = CopyStdErrToWriterAsync(Proc, LogWriter);

			bool TimedOut = !WaitWithTimeout(Proc, TimeoutMinutes, OperationName, Logger);

			try
			{
				Task.WaitAll(new[] { CopyStdOutTask, CopyStdErrTask }, TimeSpan.FromSeconds(30));
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("{OperationName}'s output streams didn't finish flushing cleanly: {Message}", OperationName, Ex.ToString());
			}
			Timer.Stop();

			int ExitCode = TimedOut ? -1 : Proc.ExitCode;
			Logger.LogInformation("Finished {OperationName} in {Elapsed} (exit code {ExitCode}{TimedOutSuffix}). Output: {OutputPath}, log: {LogFilePath}",
				OperationName, FormatElapsed(Timer.Elapsed), ExitCode, TimedOut ? ", timed out" : "", OutputPath, LogFilePath);

			return new RunResult(ExitCode, TimedOut);
		}

		/// <summary>Formats elapsed duration as e.g. "1h 02m 03s" or "02m 03s".</summary>
		private static string FormatElapsed(TimeSpan Elapsed)
		{
			return Elapsed.TotalHours >= 1
				? $"{(int)Elapsed.TotalHours}h {Elapsed.Minutes:D2}m {Elapsed.Seconds:D2}s"
				: $"{Elapsed.Minutes:D2}m {Elapsed.Seconds:D2}s";
		}

		private static async Task CopyStdErrToWriterAsync(Process Proc, StreamWriter Writer)
		{
			string Line;
			while ((Line = await Proc.StandardError.ReadLineAsync()) != null)
			{
				await Writer.WriteLineAsync(Line);
			}
		}

		/// <summary>
		/// Waits for Proc to exit, logging progress every <see cref="StatusIntervalMinutes"/> minutes and
		/// killing its process tree on timeout. Returns true if it exited on its own. Also calls the
		/// parameterless WaitForExit() afterward, since the timed overload can return before async
		/// OutputDataReceived/ErrorDataReceived callbacks finish (previously raced RunCaptureOutput's StringBuilder).
		/// </summary>
		public static bool WaitWithTimeout(Process Proc, int TimeoutMinutes, string OperationName, ILogger Logger)
		{
			DateTime StartTime = DateTime.UtcNow;
			TimeSpan Timeout = TimeSpan.FromMinutes(TimeoutMinutes);
			TimeSpan StatusInterval = TimeSpan.FromMinutes(StatusIntervalMinutes);
			TimeSpan NextStatusAt = StatusInterval;

			bool Exited = false;
			while (!Exited)
			{
				TimeSpan Elapsed = DateTime.UtcNow - StartTime;
				TimeSpan TimeLeft = Timeout - Elapsed;
				if (TimeLeft <= TimeSpan.Zero)
				{
					break;
				}

				TimeSpan WaitFor = NextStatusAt - Elapsed;
				if (WaitFor > TimeLeft)
				{
					WaitFor = TimeLeft;
				}
				if (WaitFor < TimeSpan.Zero)
				{
					WaitFor = TimeSpan.Zero;
				}

				Exited = Proc.WaitForExit((int)Math.Ceiling(WaitFor.TotalMilliseconds));
				if (Exited)
				{
					break;
				}

				Elapsed = DateTime.UtcNow - StartTime;
				if (Elapsed >= NextStatusAt)
				{
					int MinutesLeft = Math.Max(0, (int)Math.Round((Timeout - Elapsed).TotalMinutes));
					Logger.LogInformation("{OperationName} still running, will timeout in {MinutesLeft} minute(s).", OperationName, MinutesLeft);
					NextStatusAt += StatusInterval;
				}
			}

			if (Exited)
			{
				Proc.WaitForExit();
				return true;
			}

			Logger.LogWarning("{OperationName} exceeded its {TimeoutMinutes}-minute timeout; killing its process tree.", OperationName, TimeoutMinutes);
			try
			{
				Proc.Kill(entireProcessTree: true);
				Proc.WaitForExit();
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Failed to kill timed-out {OperationName} process: {Message}", OperationName, Ex.ToString());
			}
			return false;
		}
	}
}
