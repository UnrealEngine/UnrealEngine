// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Xml;
using AutomationUtils;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

#nullable enable

namespace AutomationTool.Tasks
{
	/// <summary>
	/// Parameters for the ZenCaptureLogs task
	/// </summary>
	public class ZenCaptureLogsTaskParameters
	{
		/// <summary>
		/// Directory zenserver.log is copied into. Defaults to the UAT log folder.
		/// </summary>
		[TaskParameter(Optional = true)]
		public DirectoryReference? TargetDir { get; set; }

		/// <summary>
		/// Capture when the Horde lease ends instead of the step.
		/// </summary>
		[TaskParameter(Optional = true)]
		public bool Lease { get; set; } = false;
	}

	/// <summary>
	/// Written by the task, read by the ZenCaptureLogs command when the step ends.
	/// </summary>
	public class ZenCaptureLogsSpec
	{
		/// <summary>Directory zenserver.log is copied into</summary>
		public string TargetDir { get; set; } = String.Empty;

		/// <summary>Only a zenserver.runcontext written after this belongs to the step. MinValue accepts any.</summary>
		public DateTime RegisteredUtc { get; set; }
	}

	/// <summary>
	/// Captures zenserver.log when the step or lease ends, after a failure too, without failing the step: through zen while a zenserver
	/// answers, else from the data path recorded by a zenserver.runcontext written during the step.
	/// </summary>
	[TaskElement("ZenCaptureLogs", typeof(ZenCaptureLogsTaskParameters))]
	public class ZenCaptureLogsTask : BgTaskImpl
	{
		/// <summary>Name of the captured file</summary>
		public const string LogFileName = "zenserver.log";

		readonly ZenCaptureLogsTaskParameters _parameters;

		/// <summary>
		/// Constructor
		/// </summary>
		public ZenCaptureLogsTask(ZenCaptureLogsTaskParameters parameters)
		{
			_parameters = parameters;
		}

		/// <inheritdoc/>
		public override async Task ExecuteAsync(JobContext job, HashSet<FileReference> buildProducts, Dictionary<string, HashSet<FileReference>> tagNameToFileSet)
		{
			DirectoryReference? targetDir = _parameters.TargetDir;
			if (targetDir == null)
			{
				string logFolder = CommandUtils.CmdEnv.LogFolder;
				if (String.IsNullOrEmpty(logFolder))
				{
					Logger.LogWarning("ZenCaptureLogs has no TargetDir and this run has no log folder; {File} will not be captured", LogFileName);
					return;
				}
				targetDir = new DirectoryReference(logFolder);
			}
			await RegisterCleanupAsync(new ZenCaptureLogsSpec { TargetDir = targetDir.FullName, RegisteredUtc = DateTime.UtcNow }, _parameters.Lease, Logger);
		}

		/// <inheritdoc/>
		public override void Write(XmlWriter writer)
		{
			Write(writer, _parameters);
		}

		/// <inheritdoc/>
		public override IEnumerable<string> FindConsumedTagNames()
		{
			yield break;
		}

		/// <inheritdoc/>
		public override IEnumerable<string> FindProducedTagNames()
		{
			yield break;
		}

		/// <summary>Appends the cleanup command that runs the ZenCaptureLogs UAT command on the spec. False, after a warning, when it cannot be registered.</summary>
		public static async Task<bool> RegisterCleanupAsync(ZenCaptureLogsSpec spec, bool lease, ILogger logger)
		{
			bool windows = OperatingSystem.IsWindows();
			FileReference runner = FileReference.Combine(Unreal.EngineDirectory, "Build", "BatchFiles", windows ? "RunUAT.bat" : "RunUAT.sh");
			DirectoryReference workDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "uat-zen-capture-logs-" + Guid.NewGuid().ToString("N")));
			FileReference specFile = FileReference.Combine(workDir, "spec.json");
			string logFolder = DirectoryReference.Combine(workDir, "logs").FullName;

			if (!TryShellQuote(runner.FullName, out string quotedRunner) || !TryShellQuote(specFile.FullName, out string quotedSpecFile) || !TryShellQuote(logFolder, out string quotedLogFolder))
			{
				logger.LogWarning("ZenCaptureLogs cannot put '{Runner}' or '{SpecFile}' on the cleanup command line; {File} will not be captured", runner, specFile, LogFileName);
				return false;
			}
			try
			{
				DirectoryReference.CreateDirectory(workDir);
				await FileReference.WriteAllBytesAsync(specFile, JsonSerializer.SerializeToUtf8Bytes(spec), CancellationToken.None);
			}
			catch (Exception ex)
			{
				logger.LogWarning("ZenCaptureLogs could not write {SpecFile}: {Message}; {File} will not be captured", specFile, ex.Message, LogFileName);
				return false;
			}

			// A fresh UAT clears its log folder, so the cleanup run gets its own. uebp_UATMutexNoWait lets it run while a local BuildGraph's UAT still holds the single-instance mutex.
			// Horde puts lore on PATH for the step only and the capture needs no revision control, so in Lore mode the
			// cleanup run starts without it; -NoP4 too, or IsBuildMachine could turn Perforce on.
			string sourceControlArgs = CommandUtils.LoreEnabled ? " -NoLore -NoP4" : string.Empty;
			string command = $"{quotedRunner} -NoCompile{sourceControlArgs} ZenCaptureLogs -Spec={quotedSpecFile}";
			string failureMessage = $"ZenCaptureLogs cleanup exited with an error, see the lines above. {LogFileName} was not captured.";
			if (windows)
			{
				await AddCleanupCommandsAsync(new[]
				{
					"setlocal",
					$"set \"uebp_LogFolder={logFolder}\"",
					$"set \"uebp_FinalLogFolder={logFolder}\"",
					"set uebp_UATMutexNoWait=1",
					"call " + command,
					"if errorlevel 1 echo " + failureMessage,
					"endlocal"
				}, lease);
			}
			else
			{
				await AddCleanupCommandsAsync(new[] { $"uebp_LogFolder={quotedLogFolder} uebp_FinalLogFolder={quotedLogFolder} uebp_UATMutexNoWait=1 {command} || echo '{failureMessage}'" }, lease);
			}
			logger.LogInformation("{File} will be captured into {TargetDir} when the {Scope} ends", LogFileName, spec.TargetDir, lease ? "lease" : "step");
			return true;
		}

		// Line breaks would split the cleanup script and cmd.exe cannot escape its expansion characters, so those values are rejected.
		static bool TryShellQuote(string value, out string quoted)
		{
			quoted = String.Empty;
			if (value.AsSpan().ContainsAny('\r', '\n'))
			{
				return false;
			}
			if (OperatingSystem.IsWindows())
			{
				if (value.AsSpan().ContainsAny('"', '%', '!'))
				{
					return false;
				}
				quoted = "\"" + value + "\"";
			}
			else
			{
				quoted = "'" + value.Replace("'", "'\"'\"'", StringComparison.Ordinal) + "'";
			}
			return true;
		}

		/// <summary>Captures zenserver.log as the spec describes. True when a file was copied; problems are logged, never thrown.</summary>
		public static bool Run(ZenCaptureLogsSpec spec, ILogger logger)
		{
			FileReference target = FileReference.Combine(new DirectoryReference(spec.TargetDir), LogFileName);
			if (CopyWithZen(target, logger))
			{
				return true;
			}
			DirectoryReference? dataPath = FindDataPath(spec, logger);
			return dataPath != null && CopyFromDataPath(dataPath, target, logger);
		}

		static bool CopyWithZen(FileReference target, ILogger logger)
		{
			FileReference[] candidates =
			{
				ZenUtils.GetZenExeLocation("zen"),
				FileReference.Combine(new DirectoryReference(ZenUtils.GetZenInstallPath()), OperatingSystem.IsWindows() ? "zen.exe" : "zen")
			};
			FileReference? zenExe = candidates.FirstOrDefault(FileReference.Exists);
			if (zenExe == null)
			{
				logger.LogInformation("No zen utility at {Candidates}; copying {File} from the data path instead", String.Join(" or ", candidates.AsEnumerable()), LogFileName);
				return false;
			}

			List<string> output = new List<string>();
			int exitCode;
			try
			{
				DirectoryReference.CreateDirectory(target.Directory);
				using Process process = new Process();
				process.StartInfo = new ProcessStartInfo(zenExe.FullName, "logs --copy-log " + CommandUtils.MakePathSafeToUseWithCommandLine(target.FullName))
				{
					UseShellExecute = false,
					CreateNoWindow = true,
					RedirectStandardOutput = true,
					RedirectStandardError = true
				};
				void AddOutput(object _, DataReceivedEventArgs e)
				{
					if (e.Data != null)
					{
						lock (output)
						{
							output.Add(e.Data);
						}
					}
				}
				process.OutputDataReceived += AddOutput;
				process.ErrorDataReceived += AddOutput;
				process.Start();
				process.BeginOutputReadLine();
				process.BeginErrorReadLine();
				// The whole Horde cleanup script has 30 seconds.
				bool timedOut = !process.WaitForExit((int)TimeSpan.FromSeconds(15).TotalMilliseconds);
				if (timedOut)
				{
					process.Kill(true);
					lock (output)
					{
						output.Add("zen did not finish within 15 seconds");
					}
				}
				// The untimed wait also drains the output callbacks.
				process.WaitForExit();
				exitCode = timedOut ? -1 : process.ExitCode;
			}
			catch (Exception ex)
			{
				exitCode = -1;
				lock (output)
				{
					output.Add(ex.Message);
				}
			}

			if (exitCode == 0 && FileReference.Exists(target))
			{
				logger.LogInformation("Captured {File} through zen to {Target} ({Size:N0} bytes)", LogFileName, target, new FileInfo(target.FullName).Length);
				return true;
			}
			// Without zen's "Error:" prefix a zenserver that has already exited does not read as a failure of the step.
			string reason;
			lock (output)
			{
				reason = output.Select(line => line.Trim()).FirstOrDefault(line => line.Length > 0) ?? String.Empty;
			}
			reason = reason.StartsWith("Error:", StringComparison.OrdinalIgnoreCase) ? reason.Substring(6).Trim() : reason;
			logger.LogInformation("zen could not copy {File} from a running zenserver (exit code {ExitCode}: {Reason}); copying it from the data path instead", LogFileName, exitCode, reason);
			return false;
		}

		static DirectoryReference? FindDataPath(ZenCaptureLogsSpec spec, ILogger logger)
		{
			FileReference contextFile = new FileReference(ZenUtils.GetZenRunContextFile());
			try
			{
				if (!FileReference.Exists(contextFile))
				{
					logger.LogInformation("No {ContextFile}, so no zenserver has been launched on this machine; no {File} to capture", contextFile, LogFileName);
					return null;
				}
				// Two seconds of slack for coarse file times.
				DateTime writtenUtc = FileReference.GetLastWriteTimeUtc(contextFile);
				if (spec.RegisteredUtc > DateTime.MinValue + TimeSpan.FromSeconds(2) && writtenUtc < spec.RegisteredUtc - TimeSpan.FromSeconds(2))
				{
					logger.LogInformation("{ContextFile} predates this step ({Written:u}), so no zenserver was launched during it; no {File} to capture", contextFile, writtenUtc, LogFileName);
					return null;
				}
				string? dataPath = ZenRunContext.ReadFromContextFile(contextFile)?.DataPath;
				if (String.IsNullOrWhiteSpace(dataPath))
				{
					logger.LogInformation("{ContextFile} names no data path; no {File} to capture", contextFile, LogFileName);
					return null;
				}
				return new DirectoryReference(dataPath);
			}
			catch (Exception ex)
			{
				logger.LogInformation("Could not read {ContextFile}: {Message}; no {File} to capture", contextFile, ex.Message, LogFileName);
				return null;
			}
		}

		static bool CopyFromDataPath(DirectoryReference dataPath, FileReference target, ILogger logger)
		{
			FileReference source = FileReference.Combine(dataPath, "logs", LogFileName);
			if (!FileReference.Exists(source))
			{
				logger.LogInformation("No {Source}; no {File} to capture", source, LogFileName);
				return false;
			}
			try
			{
				DirectoryReference.CreateDirectory(target.Directory);
				// zenserver keeps the file open for writing while it runs.
				using FileStream input = new FileStream(source.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
				using FileStream output = new FileStream(target.FullName, FileMode.Create, FileAccess.Write, FileShare.Read);
				input.CopyTo(output);
				logger.LogInformation("Captured {Source} ({Size:N0} bytes) to {Target}", source, output.Length, target);
				return true;
			}
			catch (UnauthorizedAccessException ex)
			{
				// A zenserver system service may keep its data path readable only by its own account.
				logger.LogInformation("Could not read {Source}: {Message}; not captured", source, ex.Message);
				return false;
			}
			catch (Exception ex)
			{
				logger.LogWarning("Could not capture {Source} to {Target}: {Message}", source, target, ex.Message);
				return false;
			}
		}
	}

	/// <summary>Command-line form of the ZenCaptureLogs task, run from the cleanup script when a step or lease ends. Nothing to capture is not an error.</summary>
	[Help("Copies zenserver.log into a directory, through zen while a zenserver answers and from the zen data path otherwise. Nothing to copy is not an error.")]
	[Help("Spec=<file>", "Spec written by the ZenCaptureLogs task")]
	[Help("TargetDir=<path>", "Directory zenserver.log is copied into, when run by hand")]
	public class ZenCaptureLogs : BuildCommand
	{
		/// <inheritdoc/>
		public override void ExecuteBuild()
		{
			ZenCaptureLogsSpec? spec;
			string? specParam = ParseParamValue("Spec");
			if (!String.IsNullOrEmpty(specParam))
			{
				spec = JsonSerializer.Deserialize<ZenCaptureLogsSpec>(FileReference.ReadAllBytes(new FileReference(specParam)));
				if (spec == null || String.IsNullOrEmpty(spec.TargetDir))
				{
					throw new AutomationException("{0} does not describe a ZenCaptureLogs capture", specParam);
				}
			}
			else
			{
				string? targetDir = ParseParamValue("TargetDir");
				if (String.IsNullOrEmpty(targetDir))
				{
					throw new AutomationException("ZenCaptureLogs needs -Spec=<file> or -TargetDir=<path>");
				}
				// Run by hand there is no step to date the runcontext against.
				spec = new ZenCaptureLogsSpec { TargetDir = new DirectoryReference(targetDir).FullName, RegisteredUtc = DateTime.MinValue };
			}
			bool captured = ZenCaptureLogsTask.Run(spec, Logger);
			Logger.LogInformation("ZenCaptureLogs {Outcome} {File} into {TargetDir}", captured ? "captured" : "did not capture", ZenCaptureLogsTask.LogFileName, spec.TargetDir);
		}
	}
}
