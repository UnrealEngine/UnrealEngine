// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Xml;
using System.Xml.Serialization;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Win32.SafeHandles;
using OpenTelemetry.Trace;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Utility functions
	/// </summary>
#pragma warning disable CA1724 // Type names should not match namespaces
	public static class Utils
#pragma warning restore CA1724
	{
		/// <summary>
		/// Searches for a flag in a set of command-line arguments.
		/// </summary>
		[Obsolete("Deprecated in UE6.0. Replace with CommandLineArguments.")]
		public static bool ParseCommandLineFlag(string[] arguments, string flagName, out int argumentIndex)
		{
			// Find an argument with the given name.
			for (argumentIndex = 0; argumentIndex < arguments.Length; argumentIndex++)
			{
				if (arguments[argumentIndex].Equals(flagName, StringComparison.OrdinalIgnoreCase))
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>
		/// Regular expression to match $(ENV) and/ or %ENV% environment variables.
		/// </summary>
		static readonly Regex s_environmentVariableRegex = new(@"\$\((.*?)\)|\%(.*?)\%", RegexOptions.None);

		/// <summary>
		/// Resolves $(ENV) and/ or %ENV% to the value of the environment variable in the passed in string.
		/// </summary>
		/// <param name="inString">String to resolve environment variable in.</param>
		/// <returns>String with environment variable expanded/ resolved.</returns>
		[Obsolete("Deprecated in UE6.0. Replace with Environment.ExpandEnvironmentVariables or ExpandVariables.")]
		public static string ResolveEnvironmentVariable(string inString)
		{
			string result = inString;

			// Try to find $(ENV) substring.
			Match m = s_environmentVariableRegex.Match(inString);

			// Iterate over all matches, resolving the match to an environment variable.
			while (m.Success)
			{
				// Convoluted way of stripping first and last character and '(' in the case of $(ENV) to get to ENV
				string environmentVariable = m.ToString();
				if (environmentVariable.StartsWith('$') && environmentVariable.EndsWith(')'))
				{
					environmentVariable = environmentVariable.Substring(1, environmentVariable.Length - 2).Replace("(", "", StringComparison.Ordinal);
				}

				if (environmentVariable.StartsWith('%') && environmentVariable.EndsWith('%'))
				{
					environmentVariable = environmentVariable.Substring(1, environmentVariable.Length - 2);
				}

				// Resolve environment variable.
				result = result.Replace(m.ToString(), Environment.GetEnvironmentVariable(environmentVariable), StringComparison.Ordinal);

				// Move on to next match. Multiple environment variables are handled correctly by regexp.
				m = m.NextMatch();
			}

			return result;
		}

		/// <summary>
		/// Expands variables in $(VarName) format in the given string. Variables are retrieved from the given dictionary, or through the environment of the current process.
		/// Any unknown variables are ignored.
		/// </summary>
		/// <param name="inputString">String to search for variable names</param>
		/// <param name="additionalVariables">Lookup of variable names to values</param>
		/// <param name="useAdditionalVariablesOnly">If true, then Environment.GetEnvironmentVariable will not be used if the var is not found in AdditionalVariables</param>
		/// <returns>String with all variables replaced</returns>
		public static string ExpandVariables(string inputString, Dictionary<string, string>? additionalVariables = null, bool useAdditionalVariablesOnly = false)
		{
			string result = inputString;
			for (int idx = result.IndexOf("$(", StringComparison.Ordinal); idx != -1; idx = result.IndexOf("$(", idx, StringComparison.Ordinal))
			{
				// Find the end of the variable name
				int endIdx = result.IndexOf(')', idx + 2);
				if (endIdx == -1)
				{
					break;
				}

				// Extract the variable name from the string
				string name = result.Substring(idx + 2, endIdx - (idx + 2));

				// Find the value for it, either from the dictionary or the environment block
				string? value = null;
				if (additionalVariables == null || !additionalVariables.TryGetValue(name, out value))
				{
					if (useAdditionalVariablesOnly == false)
					{
						value = Environment.GetEnvironmentVariable(name);
					}
					if (value == null)
					{
						idx = endIdx + 1;
						continue;
					}
				}

				// Replace the variable, or skip past it
				result = String.Concat(result.AsSpan(0, idx), value, result.AsSpan(endIdx + 1));
			}
			return result;
		}

		/// <summary>
		/// Makes sure path can be used as a command line param (adds quotes if it contains spaces)
		/// </summary>
		/// <param name="inPath">Path to convert</param>
		/// <returns></returns>
		public static string MakePathSafeToUseWithCommandLine(string inPath)
		{
			// just always quote paths if they aren't already
			if (inPath[0] != '\"')
			{
				inPath = "\"" + inPath + "\"";
			}
			return inPath;
		}

		/// <summary>
		/// Makes sure path can be used as a command line param (adds quotes if it contains spaces)
		/// </summary>
		/// <param name="inPath">Path to convert</param>
		/// <returns></returns>
		public static string MakePathSafeToUseWithCommandLine(FileReference inPath)
		{
			return MakePathSafeToUseWithCommandLine(inPath.FullName);
		}

		/// <summary>
		/// Escapes whitespace in the given command line argument with a backslash. Used on Unix-like platforms for command line arguments in shell commands.
		/// </summary>
		/// <param name="argument">The argument to escape </param>
		/// <returns>Escaped shell argument</returns>
		public static string EscapeShellArgument(string argument)
		{
			return argument.Replace(" ", "\\ ", StringComparison.Ordinal);
		}

		/// <summary>
		/// This is a faster replacement of File.ReadAllText. Code snippet based on code
		/// and analysis by Sam Allen
		/// http://dotnetperls.com/Content/File-Handling.aspx
		/// </summary>
		/// <param name="sourceFile"> Source file to fully read and convert to string</param>
		/// <returns>Textual representation of file.</returns>
		[Obsolete("Deprecated in UE6.0. Replace with FileReference.ReadAllText.")]
		public static string ReadAllText(string sourceFile)
		{
			using (StreamReader reader = new(sourceFile, System.Text.Encoding.UTF8))
			{
				return reader.ReadToEnd();
			}
		}

		/// <summary>
		/// Reads the specified environment variable
		/// </summary>
		/// <param name="varName"> the environment variable to read</param>
		/// <param name="defaultValue">the default value to use if missing</param>
		/// <returns>the value of the environment variable if found and the default value if missing</returns>
		[Obsolete("Deprecated in UE6.0. Replace with Environment.GetEnvironmentVariable(x) ?? y.")]
		public static bool GetEnvironmentVariable(string varName, bool defaultValue)
		{
			string? value = Environment.GetEnvironmentVariable(varName);
			if (value != null)
			{
				// Convert the string to its boolean value
				return Convert.ToBoolean(value);
			}
			return defaultValue;
		}

		/// <summary>
		/// Reads the specified environment variable
		/// </summary>
		/// <param name="varName"> the environment variable to read</param>
		/// <param name="defaultValue">the default value to use if missing</param>
		/// <returns>the value of the environment variable if found and the default value if missing</returns>
		[Obsolete("Deprecated in UE6.0. Replace with Environment.GetEnvironmentVariable(x) ?? y.")]
		public static string GetStringEnvironmentVariable(string varName, string defaultValue)
		{
			string? value = Environment.GetEnvironmentVariable(varName);
			if (value != null)
			{
				return value;
			}
			return defaultValue;
		}

		/// <summary>
		/// Reads the specified environment variable
		/// </summary>
		/// <param name="varName"> the environment variable to read</param>
		/// <param name="defaultValue">the default value to use if missing</param>
		/// <returns>the value of the environment variable if found and the default value if missing</returns>
		[Obsolete("Deprecated in UE6.0. Replace with Environment.GetEnvironmentVariable(x) ?? y.")]
		public static double GetEnvironmentVariable(string varName, double defaultValue)
		{
			string? value = Environment.GetEnvironmentVariable(varName);
			if (value != null)
			{
				return Convert.ToDouble(value);
			}
			return defaultValue;
		}

		/// <summary>
		/// Reads the specified environment variable
		/// </summary>
		/// <param name="varName"> the environment variable to read</param>
		/// <param name="defaultValue">the default value to use if missing</param>
		/// <returns>the value of the environment variable if found and the default value if missing</returns>
		[Obsolete("Deprecated in UE6.0. Replace with Environment.GetEnvironmentVariable(x) ?? y.")]
		public static string GetEnvironmentVariable(string varName, string defaultValue)
		{
			string? value = Environment.GetEnvironmentVariable(varName);
			if (value != null)
			{
				return value;
			}
			return defaultValue;
		}

		/// <summary>
		/// Try to launch a local process, and produce a friendly error message if it fails.
		/// Takes ownership of <paramref name="localProcess"/> and disposes it before returning; callers must not
		/// wrap it in their own using block or access it (including StartInfo) after calling this.
		/// Pass <paramref name="provideEmptyStandardInput"/> for tools that must not inherit our own descriptor 0,
		/// which is not guaranteed to be open in a process the build executor spawned.
		/// </summary>
		public static int RunLocalProcess(Process localProcess, TimeSpan? timeout = null, bool provideEmptyStandardInput = false)
		{
			int exitCode = -1;

			// release all process resources
			using (localProcess)
			{
				// validate before starting the process, so a bad Timeout can't leave an orphaned child running
				int timeoutMilliseconds = 0;
				if (timeout.HasValue)
				{
					double totalMilliseconds = timeout.Value.TotalMilliseconds;
					if (totalMilliseconds < 0.0 || totalMilliseconds > int.MaxValue)
					{
						throw new ArgumentOutOfRangeException(nameof(timeout), timeout.Value, "Timeout must be between zero and int.MaxValue milliseconds.");
					}
					timeoutMilliseconds = (int)totalMilliseconds;
				}

				localProcess.StartInfo.UseShellExecute = false;
				localProcess.StartInfo.RedirectStandardOutput = true;
				localProcess.StartInfo.RedirectStandardError = true;
				if (provideEmptyStandardInput)
				{
					// Has to be set before Start() to have any effect; the write end is closed straight after.
					localProcess.StartInfo.RedirectStandardInput = true;
				}

				try
				{
					// Start the process up and then wait for it to finish
					localProcess.Start();
					if (provideEmptyStandardInput)
					{
						// Redirecting gave the child a fresh pipe for descriptor 0; close our write end immediately
						// so anything that reads it gets EOF rather than blocking on input that will never arrive.
						localProcess.StandardInput.Close();
					}
					localProcess.BeginOutputReadLine();
					localProcess.BeginErrorReadLine();
					if (timeout.HasValue)
					{
						if (!localProcess.WaitForExit(timeoutMilliseconds))
						{
							localProcess.Kill(entireProcessTree: true);
							throw new BuildException("Process did not exit within {0}, killed: {1} {2}", timeout.Value, localProcess.StartInfo.FileName, localProcess.StartInfo.Arguments);
						}

						// The bounded overload above only waits for the process handle to signal; it doesn't
						// guarantee the async stdout/stderr readers have drained. The parameterless WaitForExit()
						// does that, but blocks until the redirected pipes hit EOF, which can hang forever if an
						// orphaned descendant (e.g. actool under a wedged CoreSimulatorService) inherited the
						// write ends. Run it on a worker thread so the drain itself stays bounded by Timeout.
						// LocalProcess has already exited at this point, so there's nothing left of it to kill;
						// an orphaned descendant that's still holding the pipe open isn't reachable through it.
						if (!Task.Run(() => localProcess.WaitForExit()).Wait(timeout.Value))
						{
							throw new BuildException("Process exited but output streams did not close within {0}, likely an orphaned child: {1} {2}", timeout.Value, localProcess.StartInfo.FileName, localProcess.StartInfo.Arguments);
						}
					}
					else
					{
						localProcess.WaitForExit();
					}
					exitCode = localProcess.ExitCode;
				}
				catch (Exception ex) when (ex is not BuildException)
				{
					throw new BuildException(ex, "Failed to start local process for action (\"{0}\"): {1} {2}", ex.Message, localProcess.StartInfo.FileName, localProcess.StartInfo.Arguments);
				}
			}

			return exitCode;
		}

		/// <summary>
		/// Runs a local process and pipes the output to the log
		/// </summary>
		public static int RunLocalProcessAndLogOutput(ProcessStartInfo startInfo, ILogger logger)
		{
			Process localProcess = new();
			localProcess.StartInfo = startInfo;
			localProcess.OutputDataReceived += (sender, args) => { LocalProcessOutput(args, false, logger); };
			localProcess.ErrorDataReceived += (sender, args) => { LocalProcessOutput(args, true, logger); };
			return RunLocalProcess(localProcess);
		}

		/// <summary>
		/// Output a line of text from a local process. Implemented as a separate function to give a useful function name in the UAT log prefix.
		/// </summary>
		static void LocalProcessOutput(DataReceivedEventArgs args, bool isError, ILogger logger)
		{
			if (args != null && args.Data != null)
			{
				if (isError)
				{
					logger.LogError("{Message}", args.Data.TrimEnd());
				}
				else
				{
					logger.LogInformation("{Message}", args.Data.TrimEnd());
				}
			}
		}

		/// <summary>
		/// Runs a local process and pipes the output to a file
		/// </summary>
		[Obsolete("Deprecated in UE6.0.")]
		public static int RunLocalProcessAndPrintfOutput(ProcessStartInfo startInfo, ILogger logger)
		{
			string appName = Path.GetFileNameWithoutExtension(startInfo.FileName);
			string logFilenameBase = String.Format("{0}_{1}", appName, DateTime.Now.ToString("yyyy.MM.dd-HH.mm.ss"));
			string logDir = Path.Combine(Unreal.EngineDirectory.FullName, "Programs", "AutomationTool", "Saved", "Logs");
			string logFilename = "";
			for (int attempt = 1; attempt < 100; ++attempt)
			{
				try
				{
					if (!Directory.Exists(logDir))
					{
						string? iniPath = UnrealBuildTool.GetRemoteIniPath();
						if (String.IsNullOrEmpty(iniPath))
						{
							break;
						}

						logDir = Path.Combine(iniPath, "Saved", "Logs");
						if (!Directory.Exists(logDir) && !Directory.CreateDirectory(logDir).Exists)
						{
							break;
						}
					}

					string logFilenameBaseToCreate = logFilenameBase;
					if (attempt > 1)
					{
						logFilenameBaseToCreate += "_" + attempt;
					}
					logFilenameBaseToCreate += ".txt";
					string logFilenameToCreate = Path.Combine(logDir, logFilenameBaseToCreate);
					if (File.Exists(logFilenameToCreate))
					{
						continue;
					}
					File.CreateText(logFilenameToCreate).Close();
					logFilename = logFilenameToCreate;
					break;
				}
				catch (IOException)
				{
					//fatal error, let report to console
					break;
				}
			}

			DataReceivedEventHandler output = (object sender, DataReceivedEventArgs args) =>
			{
				if (args != null && args.Data != null)
				{
					string data = args.Data.TrimEnd();
					if (String.IsNullOrEmpty(data))
					{
						return;
					}

					if (!String.IsNullOrEmpty(logFilename))
					{
						File.AppendAllLines(logFilename, data.Split('\n'));
					}
					else
					{
						logger.LogInformation("{Output}", data);
					}
				}
			};
			Process localProcess = new();
			localProcess.StartInfo = startInfo;
			localProcess.OutputDataReceived += output;
			localProcess.ErrorDataReceived += output;
			int exitCode = RunLocalProcess(localProcess);
			if (exitCode != 0 && !String.IsNullOrEmpty(logFilename))
			{
				logger.LogError("Process \'{AppName}\' failed. Details are in \'{LogFilename}\'", appName, logFilename);
			}

			return exitCode;
		}

		/// <summary>
		/// Runs a local process and pipes the output to the log
		/// </summary>
		public static int RunLocalProcessAndLogOutput(string command, string args, ILogger logger)
		{
			return RunLocalProcessAndLogOutput(new ProcessStartInfo(command, args), logger);
		}

		/// <summary>
		/// Runs a command line process, and returns simple StdOut output. This doesn't handle errors or return codes
		/// </summary>
		/// <returns>The entire StdOut generated from the process as a single trimmed string</returns>
		/// <param name="command">Command to run</param>
		/// <param name="args">Arguments to Command</param>
		public static string RunLocalProcessAndReturnStdOut(string command, string args) => RunLocalProcessAndReturnStdOut(command, args, null);

		/// <summary>
		/// Runs a command line process, and returns simple StdOut output. This doesn't handle errors or return codes
		/// </summary>
		/// <returns>The entire StdOut generated from the process as a single trimmed string</returns>
		/// <param name="command">Command to run</param>
		/// <param name="args">Arguments to Command</param>
		/// <param name="logger">Logger for output</param>
		public static string RunLocalProcessAndReturnStdOut(string command, string args, ILogger? logger)
		{
			return RunLocalProcessAndReturnStdOut(command, args, logger, out _);
		}

		/// <summary>
		/// Runs a command line process, and returns simple StdOut output.
		/// </summary>
		/// <returns>The entire StdOut generated from the process as a single trimmed string</returns>
		/// <param name="command">Command to run</param>
		/// <param name="args">Arguments to Command</param>
		/// <param name="exitCode">The return code from the process after it exits</param>
		public static string RunLocalProcessAndReturnStdOut(string command, string? args, out int exitCode) => RunLocalProcessAndReturnStdOut(command, args, null, out exitCode);

		/// <summary>
		/// Runs a command line process, and returns simple StdOut output.
		/// </summary>
		/// <returns>The entire StdOut generated from the process as a single trimmed string</returns>
		/// <param name="command">Command to run</param>
		/// <param name="args">Arguments to Command</param>
		/// <param name="exitCode">The return code from the process after it exits</param>
		/// <param name="logOutput">Whether to also log standard output and standard error</param>
		public static string RunLocalProcessAndReturnStdOut(string command, string? args, out int exitCode, bool logOutput) => RunLocalProcessAndReturnStdOut(command, args, logOutput ? Log.Logger : null, out exitCode);

		/// <summary>
		/// Runs a command line process, and returns simple StdOut output.
		/// </summary>
		/// <returns>The entire StdOut generated from the process as a single trimmed string</returns>
		/// <param name="command">Command to run</param>
		/// <param name="args">Arguments to Command</param>
		/// <param name="logger">Logger for output. No output if null.</param>
		/// <param name="exitCode">The return code from the process after it exits</param>
		public static string RunLocalProcessAndReturnStdOut(string command, string? args, ILogger? logger, out int exitCode)
		{
			// Process Arguments follow windows conventions in .NET Core
			// Which means single quotes ' are not considered quotes.
			// see https://github.com/dotnet/runtime/issues/29857
			// also see UE-102580
			// for rules see https://docs.microsoft.com/en-us/cpp/cpp/main-function-command-line-args
			args = args?.Replace('\'', '\"') ?? String.Empty;

			ProcessStartInfo startInfo = new(command, args);
			startInfo.UseShellExecute = false;
			startInfo.RedirectStandardInput = true;
			startInfo.RedirectStandardOutput = true;
			startInfo.RedirectStandardError = true;
			startInfo.CreateNoWindow = true;
			startInfo.StandardOutputEncoding = Encoding.UTF8;

			string fullOutput = "";
			string errorOutput = "";
			using (Process localProcess = Process.Start(startInfo)!)
			{
				StreamReader outputReader = localProcess.StandardOutput;
				// trim off any extraneous new lines, helpful for those one-line outputs
				fullOutput = outputReader.ReadToEnd().Trim();

				StreamReader errorReader = localProcess.StandardError;
				// trim off any extraneous new lines, helpful for those one-line outputs
				errorOutput = errorReader.ReadToEnd().Trim();
				if (logger != null)
				{
					if (fullOutput.Length > 0)
					{
						logger.LogInformation("{Output}", fullOutput);
					}

					if (errorOutput.Length > 0)
					{
						logger.LogError("{Output}", errorOutput);
					}
				}

				localProcess.WaitForExit();
				exitCode = localProcess.ExitCode;
			}

			// trim off any extraneous new lines, helpful for those one-line outputs
			if (errorOutput.Length > 0)
			{
				if (fullOutput.Length > 0)
				{
					fullOutput += Environment.NewLine;
				}
				fullOutput += errorOutput;
			}
			return fullOutput;
		}

		/// <summary>
		/// Find all the platforms in a given class
		/// </summary>
		/// <param name="platformClass">Class of platforms to return</param>
		/// <returns>Array of platforms in the given class</returns>
		public static UnrealTargetPlatform[] GetPlatformsInClass(UnrealPlatformClass platformClass)
		{
			return s_platformsInClass.TryGetValue(platformClass, out Lazy<UnrealTargetPlatform[]>? lazyArray)
				? lazyArray.Value
				: throw new ArgumentException($"'{(int)platformClass}' is not a valid value for {typeof(UnrealPlatformClass).Name}");

		}
		static readonly Dictionary<UnrealPlatformClass, Lazy<UnrealTargetPlatform[]>> s_platformsInClass = new()
		{
			{ UnrealPlatformClass.All, new(UnrealTargetPlatform.GetValidPlatforms) },
			{ UnrealPlatformClass.Desktop, new(() => [.. UEBuildPlatform.GetPlatformsInGroup(UnrealPlatformGroup.Desktop)]) },
			{ UnrealPlatformClass.Editor, new(() => [UnrealTargetPlatform.Win64, UnrealTargetPlatform.Linux, UnrealTargetPlatform.Mac]) },
			{ UnrealPlatformClass.Server, new(() => [UnrealTargetPlatform.Win64, UnrealTargetPlatform.Linux, UnrealTargetPlatform.LinuxArm64, UnrealTargetPlatform.Mac]) },
		};

		/// <summary>
		/// Retrieve the list of platforms in this group (if any)
		/// </summary>
		public static List<UnrealTargetPlatform> GetPlatformsInGroup(UnrealPlatformGroup group)
		{
			return UEBuildPlatform.GetPlatformsInGroup(group);
		}

		/// <summary>
		/// Given a list of supported platforms, returns a list of names of platforms that should not be supported
		/// </summary>
		/// <param name="supportedPlatforms">List of supported platforms</param>
		/// <param name="includeUnbuildablePlatforms">If true, add platforms that are present but not available for compiling</param>
		/// <param name="logger"></param>
		/// 
		/// <returns>List of unsupported platforms in string format</returns>
		public static List<string> MakeListOfUnsupportedPlatforms(List<UnrealTargetPlatform> supportedPlatforms, bool includeUnbuildablePlatforms, ILogger logger)
		{
			// Make a list of all platform name strings that we're *not* currently compiling, to speed
			// up file path comparisons later on
			List<string> otherPlatformNameStrings = [];
			{
				List<UnrealPlatformGroup> supportedGroups = [];

				// look at each group to see if any supported platforms are in it
				foreach (UnrealPlatformGroup group in UnrealPlatformGroup.GetValidGroups())
				{
					// get the list of platforms registered to this group, if any
					List<UnrealTargetPlatform> platforms = UEBuildPlatform.GetPlatformsInGroup(group);
					if (platforms != null)
					{
						// loop over each one
						foreach (UnrealTargetPlatform platform in platforms)
						{
							// if it's a compiled platform, then add this group to be supported
							if (supportedPlatforms.Contains(platform))
							{
								supportedGroups.Add(group);
							}
						}
					}
				}

				// loop over groups one more time, anything NOT in SupportedGroups is now unsupported, and should be added to the output list
				foreach (UnrealPlatformGroup group in UnrealPlatformGroup.GetValidGroups())
				{
					if (supportedGroups.Contains(group) == false)
					{
						otherPlatformNameStrings.Add(group.ToString());
					}
				}

				foreach (UnrealTargetPlatform curPlatform in UnrealTargetPlatform.GetValidPlatforms())
				{
					bool shouldConsider = true;

					// If we have a platform and a group with the same name, don't add the platform
					// to the other list if the same-named group is supported.  This is a lot of
					// lines because we need to do the comparisons as strings.
					string curPlatformString = curPlatform.ToString();
					foreach (UnrealPlatformGroup group in UnrealPlatformGroup.GetValidGroups())
					{
						if (group.ToString().Equals(curPlatformString, StringComparison.Ordinal))
						{
							shouldConsider = false;
							break;
						}
					}

					// Don't add our current platform to the list of platform sub-directory names that
					// we'll skip source files for
					if (shouldConsider && !supportedPlatforms.Contains(curPlatform))
					{
						otherPlatformNameStrings.Add(curPlatform.ToString());
					}
					// if a platform isn't available to build, then return it 
					else if (includeUnbuildablePlatforms && !UEBuildPlatform.IsPlatformAvailable(curPlatform))
					{
						otherPlatformNameStrings.Add(curPlatform.ToString());
					}
				}

				return otherPlatformNameStrings;
			}
		}

		/// <summary>
		/// Takes a path string and makes all of the path separator characters consistent. Also removes unnecessary multiple separators.
		/// </summary>
		/// <param name="filePath">File path with potentially inconsistent slashes</param>
		/// <param name="useDirectorySeparatorChar">The directory separator to use</param>
		/// <returns>File path with consistent separators</returns>
		public static string CleanDirectorySeparators(string filePath, char useDirectorySeparatorChar = '\0')
		{
			StringBuilder? cleanPath = null;
			if (useDirectorySeparatorChar == '\0')
			{
				useDirectorySeparatorChar = Path.DirectorySeparatorChar;
			}
			char prevC = '\0';
			// Don't check for double separators until we run across a valid dir name. Paths that start with '//' or '\\' can still be valid.
			bool canCheckDoubleSeparators = false;
			for (int index = 0; index < filePath.Length; ++index)
			{
				char c = filePath[index];
				if (c == '/' || c == '\\')
				{
					if (c != useDirectorySeparatorChar)
					{
						c = useDirectorySeparatorChar;
						cleanPath ??= new StringBuilder(filePath.Substring(0, index), filePath.Length);
					}

					if (canCheckDoubleSeparators && c == prevC)
					{
						cleanPath ??= new StringBuilder(filePath.Substring(0, index), filePath.Length);
						continue;
					}
				}
				else
				{
					// First non-separator character, safe to check double separators
					canCheckDoubleSeparators = true;
				}

				cleanPath?.Append(c);
				prevC = c;
			}
			return cleanPath != null ? cleanPath.ToString() : filePath;
		}

		/// <summary>
		/// Correctly collapses any ../ or ./ entries in a path.
		/// </summary>
		/// <param name="inPath">The path to be collapsed</param>
		/// <returns>true if the path could be collapsed, false otherwise.</returns>
		public static string CollapseRelativeDirectories(string inPath)
		{
			string localString = inPath;
			bool hadBackSlashes = false;
			// look to see what kind of slashes we had
			if (localString.Contains('\\', StringComparison.Ordinal))
			{
				localString = localString.Replace("\\", "/", StringComparison.Ordinal);
				hadBackSlashes = true;
			}

			string parentDir = "/..";
			int parentDirLength = parentDir.Length;

			for (; ; )
			{
				// An empty path is finished
				if (String.IsNullOrEmpty(localString))
				{
					break;
				}

				// Consider empty paths or paths which start with .. or /.. as invalid
				if (localString.StartsWith("..", StringComparison.Ordinal) || localString.StartsWith(parentDir, StringComparison.Ordinal))
				{
					return inPath;
				}

				// If there are no "/.."s left then we're done
				int index = localString.IndexOf(parentDir, StringComparison.Ordinal);
				if (index == -1)
				{
					break;
				}

				int previousSeparatorIndex = index;
				for (; ; )
				{
					// Find the previous slash
					previousSeparatorIndex = Math.Max(0, localString.LastIndexOf('/', previousSeparatorIndex - 1));

					// Stop if we've hit the start of the string
					if (previousSeparatorIndex == 0)
					{
						break;
					}

					// Stop if we've found a directory that isn't "/./"
					if ((index - previousSeparatorIndex) > 1 && (localString[previousSeparatorIndex + 1] != '.' || localString[previousSeparatorIndex + 2] != '/'))
					{
						break;
					}
				}

				// If we're attempting to remove the drive letter, that's illegal
				int colon = localString.IndexOf(':', previousSeparatorIndex);
				if (colon >= 0 && colon < index)
				{
					return inPath;
				}

				localString = String.Concat(localString.AsSpan(0, previousSeparatorIndex), localString.AsSpan(index + parentDirLength));
			}

			localString = localString.Replace("./", "", StringComparison.Ordinal);

			// restore back slashes now
			if (hadBackSlashes)
			{
				localString = localString.Replace("/", "\\", StringComparison.Ordinal);
			}

			// and pass back out
			return localString;
		}

		/// <summary>
		/// Given a file path and a directory, returns a file path that is relative to the specified directory
		/// </summary>
		/// <param name="sourcePath">File path to convert</param>
		/// <param name="relativeToDirectory">The directory that the source file path should be converted to be relative to.  If this path is not rooted, it will be assumed to be relative to the current working directory.</param>
		/// <param name="alwaysTreatSourceAsDirectory">True if we should treat the source path like a directory even if it doesn't end with a path separator</param>
		/// <returns>Converted relative path</returns>
		public static string MakePathRelativeTo(string sourcePath, string relativeToDirectory, bool alwaysTreatSourceAsDirectory = false)
		{
			if (String.IsNullOrEmpty(relativeToDirectory))
			{
				// Assume CWD
				relativeToDirectory = ".";
			}

			string absolutePath = sourcePath;
			if (!Path.IsPathRooted(absolutePath))
			{
				absolutePath = Path.GetFullPath(sourcePath);
			}
			bool sourcePathEndsWithDirectorySeparator = absolutePath.EndsWith(Path.DirectorySeparatorChar) || absolutePath.EndsWith(Path.AltDirectorySeparatorChar);
			if (alwaysTreatSourceAsDirectory && !sourcePathEndsWithDirectorySeparator)
			{
				absolutePath += Path.DirectorySeparatorChar;
			}

			Uri absolutePathUri = new(absolutePath);

			string absoluteRelativeDirectory = relativeToDirectory;
			if (!Path.IsPathRooted(absoluteRelativeDirectory))
			{
				absoluteRelativeDirectory = Path.GetFullPath(absoluteRelativeDirectory);
			}

			// Make sure the directory has a trailing directory separator so that the relative directory that
			// MakeRelativeUri creates doesn't include our directory -- only the directories beneath it!
			if (!absoluteRelativeDirectory.EndsWith(Path.DirectorySeparatorChar) && !absoluteRelativeDirectory.EndsWith(Path.AltDirectorySeparatorChar))
			{
				absoluteRelativeDirectory += Path.DirectorySeparatorChar;
			}

			// Convert to URI form which is where we can make the relative conversion happen
			Uri absoluteRelativeDirectoryUri = new(absoluteRelativeDirectory);

			// Ask the URI system to convert to a nicely formed relative path, then convert it back to a regular path string
			Uri uriRelativePath = absoluteRelativeDirectoryUri.MakeRelativeUri(absolutePathUri);
			string relativePath = Uri.UnescapeDataString(uriRelativePath.ToString()).Replace('/', Path.DirectorySeparatorChar);

			// If we added a directory separator character earlier on, remove it now
			if (!sourcePathEndsWithDirectorySeparator && alwaysTreatSourceAsDirectory && relativePath.EndsWith(Path.DirectorySeparatorChar))
			{
				relativePath = relativePath.Substring(0, relativePath.Length - 1);
			}

			return relativePath;
		}

		/*
		 * Read and write classes with xml specifiers
		 */
		private static void UnknownAttributeDelegate(object? sender, XmlAttributeEventArgs e)
		{
		}

		private static void UnknownNodeDelegate(object? sender, XmlNodeEventArgs e)
		{
		}

		/// <summary>
		/// Reads a class using XML serialization
		/// </summary>
		/// <typeparam name="T">The type to read</typeparam>
		/// <param name="fileName">The XML file to read from</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>New deserialized instance of type T</returns>
		public static T ReadClass<T>(string fileName, ILogger logger) where T : new()
		{
			T instance = new();
			StreamReader? xmlStream = null;
			try
			{
				// Get the XML data stream to read from
				xmlStream = new StreamReader(fileName);

				// Creates an instance of the XmlSerializer class so we can read the settings object
				XmlSerializer serialiser = new(typeof(T));
				// Add our callbacks for unknown nodes and attributes
				serialiser.UnknownNode += new XmlNodeEventHandler(UnknownNodeDelegate);
				serialiser.UnknownAttribute += new XmlAttributeEventHandler(UnknownAttributeDelegate);

				// Create an object graph from the XML data
				using XmlReader xmlReader = XmlReader.Create(xmlStream);
				instance = (T)serialiser.Deserialize(xmlReader)!;
			}
			catch (Exception e)
			{
				logger.LogInformation("{Output}", e.Message);
			}
			finally
			{
				// Done with the file so close it
				xmlStream?.Close();
			}

			return instance;
		}

		/// <summary>
		/// Serialize an object to an XML file
		/// </summary>
		/// <typeparam name="T">Type of the object to serialize</typeparam>
		/// <param name="data">Object to write</param>
		/// <param name="fileName">File to write to</param>
		/// <param name="defaultNameSpace">Default namespace for the output elements</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if the file was written successfully</returns>
		public static bool WriteClass<T>(T data, string fileName, string defaultNameSpace, ILogger logger)
		{
			try
			{
				FileInfo info = new(fileName);
				if (info.Exists)
				{
					info.IsReadOnly = false;
				}

				// Make sure the output directory exists
				Directory.CreateDirectory(Path.GetDirectoryName(fileName)!);

				XmlSerializerNamespaces emptyNameSpace = new();
				emptyNameSpace.Add("", defaultNameSpace);

				using StreamWriter xmlStream = new(fileName, false, Encoding.Unicode);
				XmlSerializer serialiser = new(typeof(T));

				// Add our callbacks for unknown nodes and attributes
				serialiser.UnknownNode += new XmlNodeEventHandler(UnknownNodeDelegate);
				serialiser.UnknownAttribute += new XmlAttributeEventHandler(UnknownAttributeDelegate);

				serialiser.Serialize(xmlStream, data, emptyNameSpace);
				return true;
			}
			catch (Exception e)
			{
				logger.LogInformation("{Message}", e.Message);
				return false;
			}
		}

		/// <summary>
		/// Removes multi-dot extensions from a filename (i.e. *.automation.csproj)
		/// </summary>
		/// <param name="filename">Filename to remove the extensions from</param>
		/// <returns>Clean filename.</returns>
		[Obsolete("Deprecated in UE6.0. Replace with FileReference.GetFileNameWithoutAnyExtensions.")]
		public static string GetFilenameWithoutAnyExtensions(string filename)
		{
			filename = Path.GetFileName(filename);

			int dotIndex = filename.IndexOf('.', StringComparison.Ordinal);
			if (dotIndex == -1)
			{
				return filename; // No need to copy string
			}
			else
			{
				return filename.Substring(0, dotIndex);
			}
		}

		/// <summary>
		/// Returns Filename with path but without extension.
		/// </summary>
		/// <param name="filename">Filename</param>
		/// <returns>Path to the file with its extension removed.</returns>
		[Obsolete("Deprecated in UE6.0. Replace with FileReference functionality.")]
		public static string GetPathWithoutExtension(string filename)
		{
			if (!String.IsNullOrEmpty(Path.GetExtension(filename)))
			{
				return Path.Combine(Path.GetDirectoryName(filename)!, Path.GetFileNameWithoutExtension(filename));
			}
			else
			{
				return filename;
			}
		}

		/// <summary>
		/// Returns true if the specified file's path is located under the specified directory, or any of that directory's sub-folders.  Does not care whether the file or directory exist or not.  This is a simple string-based check.
		/// </summary>
		/// <param name="filePath">The path to the file</param>
		/// <param name="directory">The directory to check to see if the file is located under (or any of this directory's subfolders)</param>
		/// <returns></returns>
		[Obsolete("Deprecated in UE6.0. Replace with FileSystemReference.IsUnderDirectory.")]
		public static bool IsFileUnderDirectory(string filePath, string directory)
		{
			string directoryPathPlusSeparator = Path.GetFullPath(directory);
			if (!directoryPathPlusSeparator.EndsWith(Path.DirectorySeparatorChar))
			{
				directoryPathPlusSeparator += Path.DirectorySeparatorChar;
			}
			return Path.GetFullPath(filePath).StartsWith(directoryPathPlusSeparator, StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Checks if given type implements given interface.
		/// </summary>
		/// <typeparam name="TInterface">Interface to check.</typeparam>
		/// <param name="testType">Type to check.</param>
		/// <returns>True if TestType implements TInterface. False otherwise.</returns>
		[Obsolete("Deprecated in UE6.0.")]
		public static bool ImplementsInterface<TInterface>(Type testType)
		{
			return Array.IndexOf(testType.GetInterfaces(), typeof(TInterface)) != -1;
		}

		/// <summary>
		/// Returns the User Settings Directory path. This matches FPlatformProcess::UserSettingsDir().
		/// NOTE: This function may return null. Some accounts (eg. the SYSTEM account on Windows) do not have a personal folder, and Jenkins
		/// runs using this account by default.
		/// </summary>
		[Obsolete("Deprecated in UE5.8. Replace with Unreal.UserSettingDirectory")]
		public static DirectoryReference? GetUserSettingDirectory() => Unreal.UserSettingDirectory;

		/// <summary>
		/// Gets the number of logical cores. We use this rather than Environment.ProcessorCount when possible to handle machines with > 64 cores (the single group limit available to the .NET framework).
		/// </summary>
		/// <returns>The number of logical cores.</returns>
		[Obsolete("Deprecated in UE5.8. Use SystemUtils.GetLogicalProcessorCount() from EpicGames.Core instead.")]
		public static int GetLogicalProcessorCount() => SystemUtils.GetLogicalProcessorCount();

		/// <summary>
		/// Gets the number of physical cores, excluding hyper threading.
		/// </summary>
		/// <returns>The number of physical cores, or -1 if it could not be obtained</returns>
		[Obsolete("Deprecated in UE5.8. Use SystemUtils.GetPhysicalProcessorCount() from EpicGames.Core instead.")]
		public static int GetPhysicalProcessorCount() => SystemUtils.GetPhysicalProcessorCount();

		/// <summary>
		/// Gets if the processor has asymmetrical cores (Windows only)
		/// </summary>
		/// <returns></returns>
		[Obsolete("Deprecated in UE5.8. Use SystemUtils.IsAsymmetricalProcessor() from EpicGames.Core instead.")]
		public static bool IsAsymmetricalProcessor() => SystemUtils.IsAsymmetricalProcessor();

		/// <summary>
		/// Gets the total memory bytes available, based on what is known to the garbage collector.
		/// </summary>
		/// <remarks>This will return a max of 2GB for a 32bit application.</remarks>
		/// <returns>The total memory available, in bytes.</returns>
		[Obsolete("Deprecated in UE5.8. Use SystemUtils.GetAvailableMemoryBytes() from EpicGames.Core instead.")]
		public static long GetAvailableMemoryBytes() => SystemUtils.GetAvailableMemoryBytes();

		/// <summary>
		/// Gets the total system memory in bytes based on what is known to the garbage collector.
		/// </summary>
		/// <remarks>This will return a max of 2GB for a 32bit application.</remarks>
		/// <returns>The total system memory, in bytes.</returns>
		[Obsolete("Deprecated in UE5.8. Use SystemUtils.GetTotalSystemMemoryBytes() from EpicGames.Core instead.")]
		public static long GetTotalSystemMemoryBytes() => SystemUtils.GetTotalSystemMemoryBytes();

		/// <summary>
		/// Gets the total memory bytes free, based on what is known to the garbage collector.
		/// </summary>
		/// <remarks>This will return a max of 2GB for a 32bit application.</remarks>
		/// <returns>The total memory free, in bytes.</returns>
		[Obsolete("Deprecated in UE5.8. Use SystemUtils.GetFreeMemoryBytes() from EpicGames.Core instead.")]
		public static long GetFreeMemoryBytes() => SystemUtils.GetFreeMemoryBytes();

		/// <summary>
		/// Gives the current CPU utilization.
		/// </summary>
		/// <param name="utilization">Percentage of CPU utilization currently.</param>
		/// <returns>Whether or not it was successful in getting the CPU utilization.</returns>
		[Obsolete("Deprecated in UE5.8. Use SystemUtils.GetTotalCpuUtilization() from EpicGames.Core instead.")]
		public static bool GetTotalCpuUtilization(out float utilization) => SystemUtils.GetTotalCpuUtilization(out utilization);

		/// <summary>
		/// Determines the maximum number of actions to execute in parallel, taking into account the resources available on this machine.
		/// </summary>
		/// <param name="maxProcessorCount">How many actions to execute in parallel. When 0 a default will be chosen based on system resources</param>
		/// <param name="processorCountMultiplier">Physical processor count multiplier for local execution. Can be below 1 to reserve CPU for other tasks.</param>
		/// <param name="considerLogicalCores">Consider logical cores when determing max actions to execute in parallel. Unused if ProcessorCountMultiplier is not 1.0.</param>
		/// <param name="memoryPerActionBytes">Limit max number of actions based on total system memory.</param>
		/// <returns>Max number of actions to execute in parallel</returns>
		public static int GetMaxActionsToExecuteInParallel(int maxProcessorCount, double processorCountMultiplier, bool considerLogicalCores, long memoryPerActionBytes)
		{
			// If non-zero then this is the number of actions that can be executed in parallel. This 
			// matches the BuildConfiguration.MaxLocalActions documentation and the <= 5.1 behavior
			if (maxProcessorCount != 0)
			{
				Log.TraceInformationOnce($"Executing up to {maxProcessorCount} actions based on MaxProcessorCount override");
				return maxProcessorCount;
			}

			// Get the number of logical processors
			int numLogicalCores = SystemUtils.GetLogicalProcessorCount();

			// Use WMI to figure out physical cores, excluding hyper threading.
			int numPhysicalCores = SystemUtils.GetPhysicalProcessorCount();
			if (numPhysicalCores == -1)
			{
				numPhysicalCores = numLogicalCores;
			}

			Log.TraceInformationOnce($"Determining max actions to execute in parallel ({numPhysicalCores} physical cores, {numLogicalCores} logical cores)");

			// The number of actions to execute in parallel is trying to keep the CPU busy enough in presence of I/O stalls.
			int maxActionsToExecuteInParallel;
			if (processorCountMultiplier != 1.0)
			{
				// The CPU has more logical cores than physical ones, aka uses hyper-threading. 
				// Use multiplier if provided
				maxActionsToExecuteInParallel = (int)(numPhysicalCores * processorCountMultiplier);

				// make sure we don't try to run more actions than cores we have
				maxActionsToExecuteInParallel = Math.Min(maxActionsToExecuteInParallel, Math.Max(numLogicalCores, numPhysicalCores));

				Log.TraceInformationOnce($"  Requested {processorCountMultiplier} process count multiplier: limiting max parallel actions to {maxActionsToExecuteInParallel}");
			}
			else if (considerLogicalCores && numLogicalCores > numPhysicalCores)
			{
				Log.TraceInformationOnce($"  Executing up to {numLogicalCores} processes, one per logical core");
				maxActionsToExecuteInParallel = numLogicalCores;
			}
			// kick off a task per physical core - evidence suggests that, in general, using more cores does not yield significantly better throughput
			else
			{
				Log.TraceInformationOnce($"  Executing up to {numPhysicalCores} processes, one per physical core");
				maxActionsToExecuteInParallel = numPhysicalCores;
			}

			// Limit number of actions to execute if the system is memory starved.
			if (memoryPerActionBytes > 0)
			{
				// The OS needs enough memory to serve all the action processes that will be spawned. Historically this check limited
				// actions based on free memory to ensure action processes weren't forced to use swap, but there's strong evidence that
				// limiting based on total system memory and relying on the OS to swap out other processes to make room is fine.
				// That said only Mac has been extensively tested here in this scenario, and does tend to have faster disk access
				// than other platforms. So for now we'll change Mac and leave Windows/Linux using the old behavior
				long availableMemoryBytes = OperatingSystem.IsMacOS() ? SystemUtils.GetTotalSystemMemoryBytes() : SystemUtils.GetFreeMemoryBytes();

				if (availableMemoryBytes != -1)
				{
					int totalMemoryActions = Convert.ToInt32(availableMemoryBytes / memoryPerActionBytes);
					if (totalMemoryActions < maxActionsToExecuteInParallel)
					{
						maxActionsToExecuteInParallel = Math.Max(1, Math.Min(maxActionsToExecuteInParallel, totalMemoryActions));
						Log.TraceInformationOnce($"  Requested {StringUtils.FormatBytesString(memoryPerActionBytes)} memory per action, {StringUtils.FormatBytesString(availableMemoryBytes)} available: limiting max parallel actions to {maxActionsToExecuteInParallel}");
					}
				}
			}

			return maxActionsToExecuteInParallel;
		}

		/// <summary>
		/// Executes a list of custom build step scripts
		/// </summary>
		/// <param name="scriptFiles">List of script files to execute</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>True if the steps succeeded, false otherwise</returns>
		public static void ExecuteCustomBuildSteps(FileReference[] scriptFiles, ILogger logger)
		{
			foreach (FileReference scriptFile in scriptFiles)
			{
				using TelemetrySpan _ = UbtTracer.StartActiveSpan(scriptFile.GetFileName());

				ProcessStartInfo startInfo = new();
				startInfo.FileName = BuildHostPlatform.Current.Shell.FullName;

				if (BuildHostPlatform.Current.ShellType == ShellType.Cmd)
				{
					startInfo.Arguments = String.Format("/C \"{0}\"", scriptFile.FullName);
				}
				else
				{
					startInfo.Arguments = String.Format("\"{0}\"", scriptFile.FullName);
				}

				int returnCode = Utils.RunLocalProcessAndLogOutput(startInfo, logger);
				if (returnCode != 0)
				{
					throw new BuildException("Custom build step {0} {1} terminated with exit code {2}", startInfo.FileName, startInfo.Arguments, returnCode);
				}
			}

			if (scriptFiles.Length > 0)
			{
				using TelemetrySpan _ = UbtTracer.StartActiveSpan("ResetCachedInfo");

				// We have to invalidate all cached file info after running the scripts, because we don't know what may have changed.
				DirectoryItem.ResetAllCachedInfo_SLOW();
			}
		}

		/// <summary>
		/// Parses a command line into a list of arguments
		/// </summary>
		/// <param name="commandLine">The command line to parse</param>
		/// <returns>List of output arguments</returns>
		public static List<string> ParseArgumentList(string commandLine)
		{
			List<string> arguments = [];

			StringBuilder currentArgument = new();
			for (int idx = 0; idx < commandLine.Length; idx++)
			{
				if (!Char.IsWhiteSpace(commandLine[idx]))
				{
					currentArgument.Clear();

					bool inQuotes = false;
					for (; idx < commandLine.Length; idx++)
					{
						if (commandLine[idx] == '\"')
						{
							inQuotes ^= true;
						}
						else if (commandLine[idx] == ' ' && !inQuotes)
						{
							break;
						}
						else
						{
							currentArgument.Append(commandLine[idx]);
						}
					}

					arguments.Add(currentArgument.ToString());
				}
			}

			return arguments;
		}

		/// <summary>
		/// Try to parse the project file from the command line
		/// </summary>
		/// <param name="arguments">The command line arguments</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="projectFile">The project file that was parsed</param>
		/// <param name="markArgumentAsUsed">Marks the Project argument as used if set to true.</param>
		/// <returns>True if the project file was parsed, false otherwise</returns>
		public static bool TryParseProjectFileArgument(CommandLineArguments arguments, ILogger logger, [NotNullWhen(true)] out FileReference? projectFile, bool markArgumentAsUsed = true)
		{
			string? candidateProjectPath = null;

			// look for -project=<path>, if it does not exist check arguments for anything that has .uproject in it
			if (!arguments.TryGetValue("-Project=", out candidateProjectPath) )
			{
				logger.LogDebug("No project argument provided while trying to parse Project File. Attempting fallback parsing to attempt to find a Project File.");

				// Go through the argument list and try to match poorly (or well..) formed arguments like 
				// EngineTest, EngineTest.uproject
				// Collaboration/FooProject
				// by checking for those in the native project list, and checking for common -Target="...... "SomeProjectFile.uproject\"" strings in the multi-target scenario.
				List<FileReference> targetProjectFiles = [];
				for (int idx = 0; idx < arguments.Count; idx++)
				{
					if (!arguments[idx].StartsWith('-') && arguments[idx].EndsWith(".uproject", StringComparison.OrdinalIgnoreCase))
					{
						candidateProjectPath = arguments[idx];

						if (markArgumentAsUsed)
						{
							arguments.MarkAsUsed(idx);
						}
						break;
					}
					else if (arguments[idx].StartsWith("-Target", StringComparison.OrdinalIgnoreCase)) // Potentially a -Target="...." aggregate argument
					{
						logger.LogDebug("-Target argument detected in original command line args. Will attempt to subparse in search of ProjectFile.");

						FileReference? targetProjectFile = null;
						CommandLineArguments subCommand = new([.. ParseArgumentList(arguments[idx])]);

						if (arguments[idx].Contains("-Project", StringComparison.OrdinalIgnoreCase)) //If there's a -Project argument, just recurse and let the rest capture. Ignore any other sources within this -Target="..."
						{
							TryParseProjectFileArgument(subCommand, logger, out targetProjectFile, markArgumentAsUsed);
						}
						else // Just extract the Target, and attempt to get a project for it.
						{
							string? potentialTarget;
							if (subCommand.TryGetValue("-Target=", out potentialTarget))
							{
								NativeProjects.TryGetProjectForTarget(potentialTarget, logger, out targetProjectFile);
							}
						}

						if(targetProjectFile != null)
						{
							targetProjectFiles.Add(targetProjectFile);
						}
					}
					else if (!arguments[idx].StartsWith("-Target", StringComparison.OrdinalIgnoreCase)) // Assume it *could* just be a raw target; this amortizes to a cheap dictionary check now.
					{
						FileReference? targetProjectFile = null;
						if (NativeProjects.TryGetProjectForTarget(arguments[idx], logger, out targetProjectFile) && targetProjectFile != null)
						{
							targetProjectFiles.Add(targetProjectFile);
						}
					}
				}
				
				if (targetProjectFiles.Count > 0 && targetProjectFiles.GroupBy(x => x.FullName.ToUpperInvariant()).Count() == 1)
				{
					// We can return early as we have already resolved a file reference.
					projectFile = targetProjectFiles[0];
					logger.LogDebug("Resolved project argument {CandidateProjectPath} to {CandidateProjectFile} through -Target resolution.", projectFile, projectFile.ToNormalizedPath());

					return true;
				}
				else if (targetProjectFiles.Count > 0 && targetProjectFiles.GroupBy(x => x.FullName.ToUpperInvariant()).Count() > 1)
				{
					logger.LogInformation("Multiple unique uprojects provided. Cannot determine a single project file to use from command line: will not apply a project scope BuildConfiguration.xml.");
				}
			}

			// We have a project file either via -project= or because there was something called .uproject in the arg list
			// so now validate it
			if (!String.IsNullOrEmpty(candidateProjectPath))
			{
				FileReference? candidateProjectFile = FileReference.FindCorrectCase(new FileReference(candidateProjectPath));

				// if the path doesn't exist then check native paths (ueprojectdirs)
				if (!FileReference.Exists(candidateProjectFile))
				{
					// clean everything the user provided to just the name and make sure it has the expected extension
					string projectName = candidateProjectFile.ChangeExtension("uproject").GetFileName();

					// check native project paths (uprojectdirs)
					IEnumerable<FileReference> nativeProjectFiles = NativeProjectsBase.EnumerateProjectFiles(logger);

					candidateProjectFile = nativeProjectFiles.Where(f => f.GetFileName().Equals(projectName, StringComparison.OrdinalIgnoreCase)).FirstOrDefault();
				}

				if (candidateProjectFile == null || !FileReference.Exists(candidateProjectFile))
				{
					// if we didn't find anything then throw an error as the user explicitly provided a uproject
					throw new Exception(String.Format("Unable to find project file based on argument {0}", candidateProjectPath));
				}

				logger.LogDebug("Resolved project argument {CandidateProjectPath} to {CandidateProjectFile}", candidateProjectPath, candidateProjectFile);
				projectFile = candidateProjectFile;
				return true;
			}

			FileReference? installedProjectFile = Unreal.GetInstalledProjectFile();
			if (installedProjectFile != null)
			{
				projectFile = installedProjectFile;
				return true;
			}

			projectFile = null;
			return false;
		}

		/// <summary>
		/// Formats a list of arguments as a command line, inserting quotes as necessary
		/// </summary>
		/// <param name="arguments">List of arguments to format</param>
		/// <returns>Command line string</returns>
		public static string FormatCommandLine(List<string> arguments)
		{
			StringBuilder commandLine = new();
			foreach (string argument in arguments)
			{
				if (commandLine.Length > 0)
				{
					commandLine.Append(' ');
				}

				if (!argument.Contains(' ', StringComparison.Ordinal))
				{
					commandLine.Append(argument);
				}
				else
				{
					int equalsIdx = argument.IndexOf('=', StringComparison.Ordinal);
					if (equalsIdx != -1 && argument[0] == '-')
					{
						commandLine.Append(argument, 0, equalsIdx + 1);
						commandLine.Append('\"');
						commandLine.Append(argument, equalsIdx + 1, argument.Length - (equalsIdx + 1));
						commandLine.Append('\"');
					}
					else
					{
						commandLine.Append('\"');
						commandLine.Append(argument);
						commandLine.Append('\"');
					}
				}
			}
			return commandLine.ToString();
		}

		/// <summary>
		/// Writes a file if the contents have changed
		/// </summary>
		/// <param name="location">Location of the file</param>
		/// <param name="contents">New contents of the file</param>
		/// <param name="logger">Logger for output</param>
		internal static void WriteFileIfChanged(FileReference location, string contents, ILogger logger)
		{
			WriteFileIfChanged(location, contents, StringComparison.Ordinal, logger);
		}

		/// <summary>
		/// Writes a file if the contents have changed
		/// </summary>
		/// <param name="location">Location of the file</param>
		/// <param name="contents">New contents of the file</param>
		/// <param name="comparison">The type of string comparison to use</param>
		/// <param name="logger">Logger for output</param>
		internal static void WriteFileIfChanged(FileReference location, string contents, StringComparison comparison, ILogger logger)
		{
			FileItem fileItem = FileItem.GetItemByFileReference(location);
			WriteFileIfChanged(fileItem, contents, comparison, logger);
		}

		/// <summary>
		/// Writes a file if the contents have changed
		/// </summary>
		/// <param name="location">Location of the file</param>
		/// <param name="contentLines">New contents of the file</param>
		/// <param name="logger">Logger for output</param>
		internal static void WriteFileIfChanged(FileReference location, IEnumerable<string> contentLines, ILogger logger)
		{
			WriteFileIfChanged(location, contentLines, StringComparison.Ordinal, logger);
		}

		/// <summary>
		/// Writes a file if the contents have changed
		/// </summary>
		/// <param name="location">Location of the file</param>
		/// <param name="contentLines">New contents of the file</param>
		/// <param name="comparison">The type of string comparison to use</param>
		/// <param name="logger">Logger for output</param>
		internal static void WriteFileIfChanged(FileReference location, IEnumerable<string> contentLines, StringComparison comparison, ILogger logger)
		{
			FileItem fileItem = FileItem.GetItemByFileReference(location);
			WriteFileIfChanged(fileItem, contentLines, comparison, logger);
		}

		/// <summary>
		/// Record each file that has been requested written, with the number of times the file has been written
		/// </summary>
		static readonly Dictionary<FileReference, (int WriteRequestCount, int ActualWriteCount)> s_writeFileIfChangedRecord = [];

		internal static FileReference? s_writeFileIfChangedTrace = null;
		internal static string s_writeFileIfChangedContext = "";

		static void RecordWriteFileIfChanged(FileReference file, bool newFile, bool changed, ILogger logger)
		{
			int newWriteRequestCount = 1;
			int newActualWriteCount = changed ? 1 : 0;

			bool overrideLogEventType = FileReference.Equals(s_writeFileIfChangedTrace, file);
			LogLevel overrideType = LogLevel.Information;

			string prefix = "";
			if (overrideLogEventType)
			{
				prefix = "[TraceWrites] ";
			}

			string context = "";
			if (!String.IsNullOrEmpty(s_writeFileIfChangedContext))
			{
				context = $" ({s_writeFileIfChangedContext})";
			}

			lock (s_writeFileIfChangedRecord)
			{
				if (s_writeFileIfChangedRecord.TryGetValue(file, out (int WriteRequestCount, int ActualWriteCount) writeRecord))
				{
					// Unexepected that a file is getting written more than once during a single execution

					newWriteRequestCount += writeRecord.WriteRequestCount;
					newActualWriteCount += writeRecord.ActualWriteCount;

					if (writeRecord.ActualWriteCount == 0)
					{
						if (newFile)
						{
							logger.Log(overrideLogEventType ? overrideType : LogLevel.Warning,
								"{Prefix}Writing a file that previously existed was not overwritten and then removed: \"{File}\"{Context}", prefix, file, context);
						}
						else
						{
							if (changed)
							{
								logger.Log(overrideLogEventType ? overrideType : LogLevel.Warning,
									"{Prefix}Writing a file that previously was not written \"{File}\"{Context}", prefix, file, context);
							}
							else
							{
								if (overrideLogEventType)
								{
									logger.Log(overrideType,
										"{Prefix}Not writing a file that was previously not written: \"{File}\"{Context}", prefix, file, context);
								}
							}
						}
					}
					else
					{
						if (newFile)
						{
							logger.Log(overrideLogEventType ? overrideType : LogLevel.Warning,
								"{Prefix}Re-writing a file that was previously written and then removed: \"{File}\"{Context}", prefix, file, context);
						}
						else
						{
							if (changed)
							{
								logger.Log(overrideLogEventType ? overrideType : LogLevel.Warning,
									"{Prefix}Re-writing a file that was previously written: \"{File}\"{Context}", prefix, file, context);
							}
							else
							{
								if (overrideLogEventType)
								{
									logger.Log(overrideType,
										"{Prefix}Not writing a file that was previously written: \"{File}\"{Context}", prefix, file, context);
								}
							}
						}
					}
				}
				else
				{
					if (FileReference.Equals(s_writeFileIfChangedTrace, file))
					{
						if (newFile)
						{
							logger.LogInformation("{Prefix}Writing new file: \"{File}\"{Context}", prefix, file, context);
						}
						else
						{
							if (changed)
							{
								logger.LogInformation("{Prefix}Writing changed file: \"{File}\"{Context}", prefix, file, context);
							}
							else
							{
								logger.LogInformation("{Prefix}Not writing unchanged file: \"{File}\"{Context}", prefix, file, context);
							}
						}
					}
				}

				s_writeFileIfChangedRecord[file] = (newWriteRequestCount, newActualWriteCount);
			}
		}

		internal static void LogWriteFileIfChangedActivity(ILogger logger)
		{
			int totalRequests = 0;
			int totalWrites = 0;
			foreach ((int requested, int actual) in s_writeFileIfChangedRecord.Values)
			{
				totalRequests += requested;
				totalWrites += actual;
			}

			logger.LogDebug("WriteFileIfChanged() wrote {TotalWrites} changed files of {TotalRequests} requested writes.", totalWrites, totalRequests);
		}

		/// <summary>
		/// Writes a file if the contents have changed
		/// </summary>
		/// <param name="fileItem">Location of the file</param>
		/// <param name="contents">New contents of the file</param>
		/// <param name="logger">Logger for output</param>
		internal static void WriteFileIfChanged(FileItem fileItem, string contents, ILogger logger)
		{
			WriteFileIfChanged(fileItem, contents, StringComparison.Ordinal, logger);
		}

		/// <summary>
		/// Writes a file if the contents have changed
		/// </summary>
		/// <param name="fileItem">Location of the file</param>
		/// <param name="contents">New contents of the file</param>
		/// <param name="comparison">The type of string comparison to use</param>
		/// <param name="logger">Logger for output</param>
		internal static void WriteFileIfChanged(FileItem fileItem, string contents, StringComparison comparison, ILogger logger)
		{
			// Only write the file if its contents have changed.
			FileReference location = fileItem.Location;
			if (!fileItem.Exists)
			{
				DirectoryReference.CreateDirectory(location.Directory);
				FileReference.WriteAllText(location, contents);
				fileItem.ResetCachedInfo();

				RecordWriteFileIfChanged(fileItem.Location, newFile: true, changed: true, logger);
			}
			else
			{
				string currentContents = FileReference.ReadAllText(fileItem.Location);
				if (!String.Equals(currentContents, contents, comparison))
				{
					FileReference backupFile = new(fileItem.FullName + ".old");
					try
					{
						logger.LogDebug("Updating {File}: contents have changed. Saving previous version to {BackupFile}.", fileItem.Location, backupFile);
						FileReference.Delete(backupFile);
						FileReference.Move(location, backupFile);
					}
					catch (Exception ex)
					{
						logger.LogWarning("Unable to rename {FileItem} to {BackupFile}", fileItem, backupFile);
						logger.LogDebug(ex, "{Ex}", ExceptionUtils.FormatExceptionDetails(ex));
					}
					FileReference.WriteAllText(location, contents);
					fileItem.ResetCachedInfo();

					RecordWriteFileIfChanged(fileItem.Location, newFile: false, changed: true, logger);
				}
				else
				{
					RecordWriteFileIfChanged(fileItem.Location, newFile: false, changed: false, logger);
				}
			}
		}

		/// <summary>
		/// Writes a file if the contents have changed
		/// </summary>
		/// <param name="fileItem">Location of the file</param>
		/// <param name="contentLines">New contents of the file</param>
		/// <param name="logger">Logger for output</param>
		internal static void WriteFileIfChanged(FileItem fileItem, IEnumerable<string> contentLines, ILogger logger)
		{
			WriteFileIfChanged(fileItem, contentLines, StringComparison.Ordinal, logger);
		}

		/// <summary>
		/// Writes a file if the contents have changed
		/// </summary>
		/// <param name="fileItem">Location of the file</param>
		/// <param name="contentLines">New contents of the file</param>
		/// <param name="comparison">The type of string comparison to use</param>
		/// <param name="logger">Logger for output</param>
		internal static void WriteFileIfChanged(FileItem fileItem, IEnumerable<string> contentLines, StringComparison comparison, ILogger logger)
		{
			string contents = String.Join(Environment.NewLine, contentLines);
			WriteFileIfChanged(fileItem, contents, comparison, logger);
		}

		/// <summary>
		/// Creates a hard link at Path pointing to PathToTarget.
		/// If that fails, copies the file at PathToTarget to Path if it's different, using Length and LastWriteTimeUtc.
		/// </summary>
		/// <param name="path">Path to create the hard link/copy file at.</param>
		/// <param name="pathToTarget">Path to which the hard link should point to/copy from.</param>
		/// <returns>True if the files were different.</returns>
		internal static bool HardLinkOrCopyIfDifferent(string path, string pathToTarget)
		{
			FileInfo info = new(path), targetInfo = new(pathToTarget);

			if (info.Exists)
			{
				if (OperatingSystem.IsWindows())
				{
					using (SafeFileHandle handle = File.OpenHandle(path), handleToTarget = File.OpenHandle(pathToTarget))
					{
						if (!Windows.GetFileInformationByHandle(handle, out Windows.BY_HANDLE_FILE_INFORMATION fileInformation) || !Windows.GetFileInformationByHandle(handleToTarget, out Windows.BY_HANDLE_FILE_INFORMATION fileInformationToTarget))
						{
							throw Marshal.GetExceptionForHR(Marshal.GetHRForLastWin32Error())!;
						}

						if (fileInformation.dwVolumeSerialNumber == fileInformationToTarget.dwVolumeSerialNumber && fileInformation.nFileIndexHigh == fileInformationToTarget.nFileIndexHigh && fileInformation.nFileIndexLow == fileInformationToTarget.nFileIndexLow)
						{
							return false;
						}
					}
				}

				// Allow 1s slop in case one of the files is on a FAT volume, and the other is not
				if (info.Length == targetInfo.Length && Math.Abs((info.LastWriteTimeUtc - targetInfo.LastWriteTimeUtc).TotalSeconds) <= 1)
				{
					return false;
				}

				info.Delete();
			}

			if (OperatingSystem.IsWindows() && Windows.CreateHardLink(path, pathToTarget))
			{
				return true;
			}

			info = targetInfo.CopyTo(path);

			info.LastWriteTimeUtc = targetInfo.LastWriteTimeUtc;
			return true;
		}

		/// <summary>
		/// Creates a hard/symbolic link at Path pointing to PathToTarget.
		/// If that fails, copies the file at PathToTarget to Path if it's different, using Length and LastWriteTimeUtc.
		/// </summary>
		/// <param name="path">Path to create the hard/symbolic link/copy file at.</param>
		/// <param name="pathToTarget">Path to which the hard/symbolic link should point to/copy from.</param>
		/// <returns>True if the files were different.</returns>
		internal static bool LinkOrCopyIfDifferent(string path, string pathToTarget)
		{
			FileInfo info = new(path), targetInfo = new(pathToTarget);

			if (info.Exists)
			{
				if (info.LinkTarget == null)
				{
					if (OperatingSystem.IsWindows())
					{
						using (SafeFileHandle handle = File.OpenHandle(path), handleToTarget = File.OpenHandle(pathToTarget))
						{
							if (!Windows.GetFileInformationByHandle(handle, out Windows.BY_HANDLE_FILE_INFORMATION fileInformation) || !Windows.GetFileInformationByHandle(handleToTarget, out Windows.BY_HANDLE_FILE_INFORMATION fileInformationToTarget))
							{
								throw Marshal.GetExceptionForHR(Marshal.GetHRForLastWin32Error())!;
							}

							if (fileInformation.dwVolumeSerialNumber == fileInformationToTarget.dwVolumeSerialNumber && fileInformation.nFileIndexHigh == fileInformationToTarget.nFileIndexHigh && fileInformation.nFileIndexLow == fileInformationToTarget.nFileIndexLow)
							{
								return false;
							}
						}
					}

					// Allow 1s slop in case one of the files is on a FAT volume, and the other is not
					if (info.Length == targetInfo.Length && Math.Abs((info.LastWriteTimeUtc - targetInfo.LastWriteTimeUtc).TotalSeconds) <= 1)
					{
						return false;
					}
				}
				else if (info.LinkTarget == targetInfo.FullName)
				{
					// Allow 1s slop in case one of the files is on a FAT volume, and the other is not
					if (Math.Abs((info.LastWriteTimeUtc - targetInfo.LastWriteTimeUtc).TotalSeconds) <= 1)
					{
						return false;
					}

					info.LastWriteTimeUtc = targetInfo.LastWriteTimeUtc;
					return true;
				}

				info.Delete();
			}

			if (OperatingSystem.IsWindows() && Windows.CreateHardLink(path, pathToTarget))
			{
				return true;
			}

			try
			{
				info.CreateAsSymbolicLink(targetInfo.FullName);
			}
			catch (IOException)
			{
				info = targetInfo.CopyTo(path);
			}

			info.LastWriteTimeUtc = targetInfo.LastWriteTimeUtc;
			return true;
		}

		internal static class Windows
		{
			[DllImport("Kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
			public static extern bool CreateHardLink(string lpFileName, string lpExistingFileName, [Optional] nuint lpSecurityAttributes);

#pragma warning disable IDE1006, SA1305 // The field names match the Win32 headers these structs come from
			[StructLayout(LayoutKind.Sequential)]
			public struct FILETIME
			{
				public uint dwLowDateTime;
				public uint dwHighDateTime;
			}

			[StructLayout(LayoutKind.Sequential)]
			public struct BY_HANDLE_FILE_INFORMATION
			{
				public uint dwFileAttributes;
				public FILETIME ftCreationTime;
				public FILETIME ftLastAccessTime;
				public FILETIME ftLastWriteTime;
				public uint dwVolumeSerialNumber;
				public uint nFileSizeHigh;
				public uint nFileSizeLow;
				public uint nNumberOfLinks;
				public uint nFileIndexHigh;
				public uint nFileIndexLow;
			}
#pragma warning restore IDE1006, SA1305

			[DllImport("Kernel32.dll", SetLastError = true)]
			public static extern bool GetFileInformationByHandle(SafeFileHandle hFile, out BY_HANDLE_FILE_INFORMATION lpFileInformation);
		}
	}
}
