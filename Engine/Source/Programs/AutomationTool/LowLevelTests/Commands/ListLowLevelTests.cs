// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading.Tasks;
using AutomationTool;
using UnrealBuildBase;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using LowLevelTests.Coverage.Core;

namespace LowLevelTests
{
	/// <summary>Lists tests or modules from a low level test executable.</summary>
	public class ListLowLevelTests : BuildCommand
	{
		// From -OutputFile=; if set, result is also written here for BuildGraph's <ReadFile>.
		private string OutputFile;

		public override ExitCode Execute()
		{
			string buildPath = ParseParamValue("Build", null);
			string listMode = ParseParamValue("List", "Tests");
			OutputFile = ParseParamValue("OutputFile", null);

			if (string.IsNullOrEmpty(buildPath))
			{
				Logger.LogError("No build path specified. Use -Build=<path-to-executable>");
				return ExitCode.Error_Arguments;
			}

			if (!Path.IsPathRooted(buildPath))
			{
				buildPath = Path.Combine(Unreal.RootDirectory.FullName, buildPath);
			}

			FileReference executablePath = null;
			if (File.Exists(buildPath))
			{
				executablePath = new FileReference(buildPath);
			}
			else if (Directory.Exists(buildPath))
			{
				string[] exeFiles = Directory.GetFiles(buildPath, "*.exe");
				if (exeFiles.Length == 0)
				{
					Logger.LogError("No executable found in directory: {BuildPath}", buildPath);
					return ExitCode.Error_Arguments;
				}
				executablePath = new FileReference(exeFiles[0]);
			}
			else
			{
				Logger.LogError("Build path does not exist: {BuildPath}", buildPath);
				return ExitCode.Error_Arguments;
			}

			if (!FileReference.Exists(executablePath))
			{
				Logger.LogError("Executable not found: {ExecutablePath}", executablePath);
				return ExitCode.Error_Arguments;
			}

			if (listMode.Equals("Tests", StringComparison.OrdinalIgnoreCase))
			{
				return ListTests(executablePath);
			}
			else if (listMode.Equals("Modules", StringComparison.OrdinalIgnoreCase))
			{
				return ListModules(executablePath);
			}
			else
			{
				Logger.LogError("Unknown list mode: {ListMode}. Use -List=Tests or -List=Modules", listMode);
				return ExitCode.Error_Arguments;
			}
		}

		private ExitCode ListTests(FileReference executable)
		{
			string output = RunTestExecutable(executable, "--list-tests");
			if (output == null)
			{
				return ExitCode.Error_Unknown;
			}

			// Catch2 test names start with exactly 2 spaces; tags are indented further
			foreach (string line in output.Split('\n'))
			{
				if (line.StartsWith("  ") && !line.StartsWith("      "))
				{
					string trimmed = line.Trim();
					if (!string.IsNullOrEmpty(trimmed))
					{
						Logger.LogInformation("{TestName}", trimmed);
					}
				}
			}

			return ExitCode.Success;
		}

		private ExitCode ListModules(FileReference executable)
		{
			string output = RunTestExecutable(executable, "--list-tests --verbosity high");
			if (output == null)
			{
				return ExitCode.Error_Unknown;
			}

			HashSet<string> seenModules = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			List<string> modules = new List<string>();

			// Matches file paths in Catch2 verbose output, e.g. "TestFile.cpp(123)"
			Regex pathRegex = new Regex(@"([A-Za-z]:[^\(]+\.cpp)\((\d+)\)", RegexOptions.Compiled);

			// Joins line-wrapped path sections (indented 4+ spaces)
			string[] lines = output.Split('\n');
			StringBuilder currentPath = new StringBuilder();

			foreach (string line in lines)
			{
				if (line.StartsWith("    ") && currentPath.Length > 0)
				{
					currentPath.Append(line.Trim());
				}
				else
				{
					if (currentPath.Length > 0)
					{
						Match match = pathRegex.Match(currentPath.ToString());
						if (match.Success)
						{
							string filePath = match.Groups[1].Value;
							string moduleName = ModulePathUtils.ExtractModuleName(filePath);

							if (!string.IsNullOrEmpty(moduleName) && !seenModules.Contains(moduleName))
							{
								seenModules.Add(moduleName);
								modules.Add(moduleName);
							}
						}
						currentPath.Clear();
					}

					if (line.StartsWith("    "))
					{
						currentPath.Append(line.Trim());
					}
				}
			}

			if (currentPath.Length > 0)
			{
				Match match = pathRegex.Match(currentPath.ToString());
				if (match.Success)
				{
					string filePath = match.Groups[1].Value;
					string moduleName = ModulePathUtils.ExtractModuleName(filePath);

					if (!string.IsNullOrEmpty(moduleName) && !seenModules.Contains(moduleName))
					{
						seenModules.Add(moduleName);
						modules.Add(moduleName);
					}
				}
			}

			if (modules.Count > 0)
			{
				string modulesLine = string.Join(",", modules);
				Logger.LogInformation("{Modules}", modulesLine);
				WriteOutputFile(modulesLine);
			}

			return ExitCode.Success;
		}

		private void WriteOutputFile(string Content)
		{
			if (string.IsNullOrEmpty(OutputFile))
			{
				return;
			}

			string ResolvedPath = Path.IsPathRooted(OutputFile) ? OutputFile : Path.Combine(Unreal.RootDirectory.FullName, OutputFile);
			Directory.CreateDirectory(Path.GetDirectoryName(ResolvedPath));
			File.WriteAllText(ResolvedPath, Content);
			Logger.LogInformation("Wrote result to {OutputFile}", ResolvedPath);
		}

		private string RunTestExecutable(FileReference executable, string arguments)
		{
			try
			{
				ProcessStartInfo startInfo = new ProcessStartInfo
				{
					FileName = executable.FullName,
					Arguments = arguments,
					WorkingDirectory = executable.Directory.FullName,
					RedirectStandardOutput = true,
					RedirectStandardError = true,
					UseShellExecute = false,
					CreateNoWindow = true
				};

				using (Process process = Process.Start(startInfo))
				{
					// Read both streams concurrently, not sequentially - draining stdout fully before
					// starting stderr can deadlock if the child fills the stderr pipe buffer first (it
					// blocks writing stderr, so it never closes stdout either). See TimeoutProcessRunner,
					// which avoids the same hazard via BeginOutputReadLine/BeginErrorReadLine.
					Task<string> outputTask = process.StandardOutput.ReadToEndAsync();
					Task<string> errorTask = process.StandardError.ReadToEndAsync();
					Task.WaitAll(outputTask, errorTask);
					process.WaitForExit();

					if (!string.IsNullOrEmpty(errorTask.Result))
					{
						Logger.LogWarning("Test executable stderr: {Error}", errorTask.Result);
					}

					return outputTask.Result;
				}
			}
			catch (Exception ex)
			{
				Logger.LogError("Failed to run test executable: {Message}", ex.Message);
				return null;
			}
		}
	}
}
