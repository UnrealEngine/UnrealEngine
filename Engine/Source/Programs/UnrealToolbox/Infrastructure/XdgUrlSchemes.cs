// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.ComponentModel;
using System.Diagnostics;
using System.Text;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	/// <summary>
	/// Registers Toolbox as the handler for a URL scheme on Linux desktops, the equivalent of the HKCU\SOFTWARE\Classes
	/// keys that App.RegisterProtocol writes on Windows. xdg-open and browsers look for a desktop entry that lists
	/// x-scheme-handler/&lt;scheme&gt;, and use the default xdg-mime records for that type in mimeapps.list.
	/// </summary>
	static class XdgUrlSchemes
	{
		static readonly TimeSpan s_xdgMimeTimeout = TimeSpan.FromSeconds(10);

		// Desktop entry Exec arguments that contain any of these must be quoted.
		static readonly char[] s_reservedExecCharacters = " \t\"'\\><~|&;$*?#()`".ToCharArray();

		public static void Register(string scheme, IReadOnlyList<string> launchCommand, ILogger logger)
		{
			string desktopFileName = GetDesktopFileName(scheme);
			string applicationsDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "applications");
			Directory.CreateDirectory(applicationsDir);

			string desktopFile = Path.Combine(applicationsDir, desktopFileName);
			string desktopEntry = CreateDesktopEntry(scheme, launchCommand);
			if (!File.Exists(desktopFile) || File.ReadAllText(desktopFile) != desktopEntry)
			{
				File.WriteAllText(desktopFile, desktopEntry);
			}

			// Set the default every time, as Windows rewrites its registry keys. "xdg-mime query default" cannot show whether it is
			// already set, because without a default it reports any desktop entry that lists the type, including this one.
			RunXdgMime(new[] { "default", desktopFileName, $"x-scheme-handler/{scheme}" }, logger);
		}

		internal static string GetDesktopFileName(string scheme) => $"com.epicgames.UnrealToolbox.{scheme}.desktop";

		/// <summary>
		/// Gets the command that starts this Toolbox build the same way this process was started, with the same data directory,
		/// before the URL handler's own options. Windows registers UnrealToolbox.exe. A process started as "dotnet UnrealToolbox.dll"
		/// registers that dotnet host, because the apphost next to the assembly may not find the runtime the host found.
		/// </summary>
		internal static IReadOnlyList<string> GetLaunchCommand(string assemblyFile, string? processPath, string? dotNetRoot, string? dataDirOverride)
		{
			List<string> command = new List<string>(GetHostCommand(assemblyFile, processPath, dotNetRoot));
			if (dataDirOverride != null)
			{
				// The handler queues the URL and signals in its data directory, so it only reaches an instance that uses the same one.
				command.Add($"-DataDir={dataDirOverride}");
			}
			return command;
		}

		/// <summary>
		/// Gets the command that starts another Toolbox build, such as the installed copy, the way this process was started: through the
		/// same dotnet host, or through that build's apphost. A build without an apphost starts with "dotnet", as the self-updater starts it.
		/// </summary>
		internal static IReadOnlyList<string> GetLaunchCommandFor(string assemblyFile, string currentAssemblyFile, string? processPath, string? dotNetRoot)
			=> GetLaunchCommand(assemblyFile, IsRunningAppHost(currentAssemblyFile, processPath) ? null : processPath, dotNetRoot, dataDirOverride: null);

		static bool IsRunningAppHost(string assemblyFile, string? processPath)
		{
			string appHost = Path.ChangeExtension(assemblyFile, null);
			return processPath == null ? File.Exists(appHost) : String.Equals(Path.GetFullPath(processPath), Path.GetFullPath(appHost), StringComparison.Ordinal);
		}

		static IReadOnlyList<string> GetHostCommand(string assemblyFile, string? processPath, string? dotNetRoot)
		{
			string appHost = Path.ChangeExtension(assemblyFile, null);
			if (!IsRunningAppHost(assemblyFile, processPath))
			{
				return new[] { processPath ?? "dotnet", assemblyFile };
			}
			if (String.IsNullOrEmpty(dotNetRoot))
			{
				return new[] { appHost };
			}
			// A framework-dependent apphost finds the runtime through DOTNET_ROOT, which a browser does not pass to the handler it starts.
			return new[] { "env", $"DOTNET_ROOT={dotNetRoot}", appHost };
		}

		internal static string CreateDesktopEntry(string scheme, IReadOnlyList<string> launchCommand)
		{
			// The launcher passes the URL as a single argument in place of %u, so it cannot add options the way a split URL could.
			string exec = $"{String.Join(' ', launchCommand.Select(QuoteExecArgument))} -quiet {Program.EndOfOptions} %u";

			StringBuilder builder = new StringBuilder();
			builder.Append("[Desktop Entry]\n");
			builder.Append("Type=Application\n");
			builder.Append("Name=Unreal Toolbox\n");
			builder.Append($"Exec={exec}\n");
			builder.Append($"MimeType=x-scheme-handler/{scheme};\n");
			builder.Append("NoDisplay=true\n");
			builder.Append("Terminal=false\n");
			return builder.ToString();
		}

		/// <summary>
		/// Quotes an argument for a desktop entry Exec key. An argument with reserved characters is put in double quotes, with ", `, $
		/// and \ escaped by a backslash. A literal % is written %%. The key is then read as a string value, which doubles each backslash.
		/// </summary>
		internal static string QuoteExecArgument(string argument)
		{
			if (argument.Any(Char.IsControl))
			{
				throw new ArgumentException("Desktop entry arguments cannot contain control characters.", nameof(argument));
			}

			string quoted = argument;
			if (argument.Length == 0 || argument.IndexOfAny(s_reservedExecCharacters) >= 0)
			{
				StringBuilder builder = new StringBuilder("\"");
				foreach (char character in argument)
				{
					if (character is '"' or '`' or '$' or '\\')
					{
						builder.Append('\\');
					}
					builder.Append(character);
				}
				quoted = builder.Append('"').ToString();
			}
			return quoted.Replace("%", "%%", StringComparison.Ordinal).Replace("\\", "\\\\", StringComparison.Ordinal);
		}

		static string? RunXdgMime(IReadOnlyList<string> arguments, ILogger logger)
		{
			ProcessStartInfo startInfo = new ProcessStartInfo("xdg-mime")
			{
				RedirectStandardOutput = true,
				RedirectStandardError = true,
				UseShellExecute = false,
			};
			foreach (string argument in arguments)
			{
				startInfo.ArgumentList.Add(argument);
			}

			try
			{
				using Process process = Process.Start(startInfo)!;
				Task<string> output = process.StandardOutput.ReadToEndAsync();
				Task<string> error = process.StandardError.ReadToEndAsync();
				if (!process.WaitForExit(s_xdgMimeTimeout))
				{
					logger.LogWarning("xdg-mime {Arguments} did not finish within {Timeout}.", String.Join(' ', arguments), s_xdgMimeTimeout);
					try
					{
						// xdg-mime is a shell script, so stop the commands it started too.
						process.Kill(entireProcessTree: true);
					}
					catch (Exception ex) when (ex is InvalidOperationException or Win32Exception)
					{
						// It may have exited after the wait timed out.
					}
					return null;
				}
				if (process.ExitCode != 0)
				{
					logger.LogWarning("xdg-mime {Arguments} failed with exit code {ExitCode}: {Error}", String.Join(' ', arguments), process.ExitCode, error.Result.Trim());
					return null;
				}
				return output.Result;
			}
			catch (Win32Exception ex)
			{
				logger.LogWarning(ex, "Unable to run xdg-mime, so links will not open Unreal Toolbox. Install xdg-utils to register the URL handler.");
				return null;
			}
		}
	}
}
