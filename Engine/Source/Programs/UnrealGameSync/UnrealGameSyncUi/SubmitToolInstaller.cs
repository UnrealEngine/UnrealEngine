// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Net.Http;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Xml.Linq;
using EpicGames.Core;
using UnrealGameSync;

namespace UnrealGameSyncUi
{
	/// <summary>
	/// Installs Submit Tool and registers it as a P4V custom tool, so it can be launched from P4V's Tools
	/// menu the way it is on Windows.
	///
	/// The WinForms client does this through its tool framework: 'ugs tools' downloads a package from the
	/// depot path in Deployment.json and runs the InstallCommand from the descriptor beside it. None of that
	/// reaches Linux or macOS - ToolsCommand is gated to Windows, only the Windows build is submitted to
	/// that depot path, and the descriptor's InstallCommand is a Windows executable. The other platforms
	/// are published to Horde instead, as 'submit-tool-linux' and 'submit-tool-mac'.
	///
	/// So this goes straight at it: fetch the Horde package, unpack it, and write the P4V entry. Two
	/// deliberate differences from running the shipped script:
	///
	///  - The entry is written with System.Xml rather than by shelling out to xmlstarlet, which the script
	///    requires and which is not installed by default on any distro I have seen.
	///  - The '-n --args' prefix is only included on macOS, where P4V opens a .app bundle. On Linux the
	///    command is a shell script, so those tokens would reach the tool as stray arguments.
	/// </summary>
	static class SubmitToolInstaller
	{
		/// <summary>
		/// The Horde tool id for this host. Published by Engine/Restricted/NotForLicensees/Build/
		/// SubmitTool.xml, from the same job and changelist as the Windows and Mac builds.
		/// </summary>
		static string HordeToolId => OperatingSystem.IsMacOS() ? "submit-tool-mac" : "submit-tool-linux";
		static string LauncherPath => OperatingSystem.IsMacOS() ? "Mac/SubmitTool.app" : "Linux/SubmitTool.sh";
		static string BinaryPath => OperatingSystem.IsMacOS()
			? "Mac/SubmitTool.app/Contents/MacOS/SubmitTool"
			: "Linux/Engine/Binaries/Linux/SubmitTool";

		/// <summary>
		/// Name of the P4V custom tool, and the menu entry it appears under. The package carries the same
		/// value in P4VId.txt, which is preferred when present so this tracks whatever the build publishes.
		/// </summary>
		const string DefaultMenuName = "SubmitTool";

		/// <summary>
		/// What P4V substitutes into the tool's arguments: $p the port, $u the user, $c the workspace and
		/// %p the selected pending changelist.
		///
		/// The workspace root is passed as a literal path rather than as P4V's $r. P4V substitutes whole
		/// whitespace-delimited tokens, so a quoted "$r" - which is what the shipped install scripts write,
		/// and what a path that might contain spaces needs - is not recognised and arrives at the tool
		/// verbatim. SubmitTool then builds every tool path on top of it, and reports things like
		///     Task 'Build UAT' executable is not found on disk: $r/Engine/Build/BatchFiles/RunUAT.sh
		/// The root is known here anyway, so there is nothing to gain from asking P4V for it. The cost is
		/// that the entry names one workspace: running Install again from another project repoints it.
		/// </summary>
		const string ToolArgumentsFormat = "-server $p -user $u -client $c -root-dir \"{0}\" -cl %p";

		public sealed record Result(bool Ok, string Log, string? Error);

		public static async Task<Result> InstallAsync(DirectoryReference workspaceRoot, HttpClient httpClient, CancellationToken cancellationToken)
		{
			List<string> log = new List<string>();
			try
			{
				string? hordeUrl = DeploymentSettings.Instance.HordeUrl;
				if (String.IsNullOrEmpty(hordeUrl))
				{
					return new Result(false, String.Join('\n', log), "No Horde server is configured in Deployment.json, so there is nowhere to fetch Submit Tool from.");
				}

				DirectoryReference toolDir = GetToolDir();
				DirectoryReference stagingDir = new DirectoryReference(toolDir.FullName + ".new");
				FileReference zipFile = new FileReference(toolDir.FullName + ".zip");

				DirectoryReference.CreateDirectory(toolDir.ParentDirectory!);
				TryDelete(stagingDir);

				// Latest deployment: no id means Horde serves whatever is current, which is what the tool's
				// own updater tracks too.
				string url = $"{hordeUrl.TrimEnd('/')}/api/v1/tools/{HordeToolId}?action=zip";
				log.Add($"Downloading {url}");

				using (HttpResponseMessage response = await httpClient.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, cancellationToken))
				{
					if (!response.IsSuccessStatusCode)
					{
						return new Result(false, String.Join('\n', log), $"Horde returned {(int)response.StatusCode} for {HordeToolId}.");
					}

					FileReference.Delete(zipFile);
					using (FileStream output = FileReference.Open(zipFile, FileMode.Create, FileAccess.Write, FileShare.None))
					{
						await response.Content.CopyToAsync(output, cancellationToken);
					}
				}

				long sizeMb = FileReference.Exists(zipFile) ? new FileInfo(zipFile.FullName).Length / (1024 * 1024) : 0;
				log.Add($"Downloaded {sizeMb} MB, extracting to {toolDir}");

				await ExtractPackageAsync(zipFile, stagingDir, cancellationToken);
				FileReference.Delete(zipFile);

				if (!HasLauncher(stagingDir) || !FileReference.Exists(FileReference.Combine(stagingDir, BinaryPath)))
				{
					TryDelete(stagingDir);
					return new Result(false, String.Join('\n', log), $"The package did not contain {LauncherPath} and {BinaryPath}; expected {HordeToolId}.");
				}

				// Swap the unpacked copy into place only once it looks complete, so a failed download cannot
				// leave a half-installed tool behind a working P4V entry.
				TryDelete(toolDir);
				Directory.Move(stagingDir.FullName, toolDir.FullName);

				// ZipFile does not carry the entries' unix modes across on every runtime, and the launcher
				// has to be executable for P4V to run it. It chmods the binary beside it on the way in.
				if (!OperatingSystem.IsMacOS())
				{
					MakeExecutable(FileReference.Combine(toolDir, LauncherPath), log);
				}
				MakeExecutable(FileReference.Combine(toolDir, BinaryPath), log);

				string menuName = ReadMenuName(toolDir);
				FileReference customTools = GetP4vCustomToolsFile();
				string command = Path.Combine(toolDir.FullName, LauncherPath);
				string arguments = (OperatingSystem.IsMacOS() ? "-n --args " : String.Empty)
					+ String.Format(ToolArgumentsFormat, workspaceRoot.FullName);

				WriteP4vCustomTool(customTools, menuName, command, arguments);
				log.Add($"Registered '{menuName}' in {customTools}");
				log.Add($"  Command:   {command}");
				log.Add($"  Arguments: {arguments}");
				log.Add("");
				log.Add($"Restart P4V, then find '{menuName}' under Tools. Right-click a pending changelist to submit it.");

				return new Result(true, String.Join('\n', log), null);
			}
			catch (Exception ex) when (ex is not OperationCanceledException)
			{
				return new Result(false, String.Join('\n', log), ex.Message);
			}
		}

		/// <summary>
		/// Whether Submit Tool has been installed by this front end, so the link can say Install or Update.
		/// </summary>
		public static bool IsInstalled()
		{
			return HasLauncher(GetToolDir());
		}

		static bool HasLauncher(DirectoryReference toolDir) => OperatingSystem.IsMacOS()
			? DirectoryReference.Exists(DirectoryReference.Combine(toolDir, LauncherPath))
			: FileReference.Exists(FileReference.Combine(toolDir, LauncherPath));

		static async Task ExtractPackageAsync(FileReference zipFile, DirectoryReference stagingDir, CancellationToken cancellationToken)
		{
			if (!OperatingSystem.IsMacOS())
			{
				await ZipFile.ExtractToDirectoryAsync(zipFile.FullName, stagingDir.FullName, cancellationToken);
				return;
			}

			// Preserve executable modes and framework symlinks inside the signed Mac app bundle.
			using Process process = new Process();
			process.StartInfo = new ProcessStartInfo("/usr/bin/ditto") { UseShellExecute = false, RedirectStandardError = true };
			foreach (string arg in new[] { "-x", "-k", zipFile.FullName, stagingDir.FullName })
			{
				process.StartInfo.ArgumentList.Add(arg);
			}
			process.Start();
			Task<string> stderr = process.StandardError.ReadToEndAsync(cancellationToken);
			try
			{
				await process.WaitForExitAsync(cancellationToken);
			}
			catch (OperationCanceledException)
			{
				process.Kill(true);
				throw;
			}
			string error = await stderr;
			if (process.ExitCode != 0)
			{
				throw new IOException($"Unable to extract Submit Tool: {error}");
			}
		}

		/// <summary>
		/// Alongside the tools the WinForms client unpacks, under the same per-user UGS directory.
		/// </summary>
		static DirectoryReference GetToolDir()
		{
			DirectoryReference configDir = OperatingSystem.IsWindows()
				? DirectoryReference.Combine(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.LocalApplicationData)!, "UnrealGameSync")
				: DirectoryReference.Combine(DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.UserProfile)!, ".config", "UnrealGameSync");
			return DirectoryReference.Combine(configDir, "Tools", "SubmitTool");
		}

		/// <summary>
		/// Where P4V keeps custom tool definitions, matching each platform's InstallSubmitTool.sh.
		/// </summary>
		static FileReference GetP4vCustomToolsFile()
		{
			DirectoryReference homeDir = DirectoryReference.GetSpecialFolder(Environment.SpecialFolder.UserProfile)!;
			DirectoryReference dir = OperatingSystem.IsMacOS()
				? DirectoryReference.Combine(homeDir, "Library", "Preferences", "com.perforce.p4v")
				: DirectoryReference.Combine(homeDir, ".p4qt");
			DirectoryReference.CreateDirectory(dir);
			return FileReference.Combine(dir, "customtools.xml");
		}

		static string ReadMenuName(DirectoryReference toolDir)
		{
			FileReference idFile = FileReference.Combine(toolDir, "P4VId.txt");
			if (FileReference.Exists(idFile))
			{
				string name = File.ReadAllText(idFile.FullName).Trim();
				if (name.Length > 0)
				{
					return name;
				}
			}
			return DefaultMenuName;
		}

		static void MakeExecutable(FileReference file, List<string> log)
		{
			if (!FileReference.Exists(file))
			{
				return;
			}
			try
			{
				UnixFileMode mode = File.GetUnixFileMode(file.FullName);
				File.SetUnixFileMode(file.FullName, mode | UnixFileMode.UserExecute | UnixFileMode.GroupExecute);
			}
			catch (Exception ex)
			{
				log.Add($"Warning: could not mark {file} executable: {ex.Message}");
			}
		}

		/// <summary>
		/// Adds or replaces one entry in P4V's custom tool list, keeping any other tools already defined.
		/// The document shape - and the perforce-xml-version comment, which P4V writes itself - matches the
		/// other files in ~/.p4qt.
		/// </summary>
		static void WriteP4vCustomTool(FileReference file, string name, string command, string arguments)
		{
			// P4V leaves a zero-length file behind before any tool has been defined, so an empty or
			// unparseable document is treated the same as a missing one.
			XDocument? document = null;
			string existing = FileReference.Exists(file) ? File.ReadAllText(file.FullName) : String.Empty;
			if (!String.IsNullOrWhiteSpace(existing))
			{
				try
				{
					document = XDocument.Parse(existing);
				}
				catch (Exception)
				{
					document = null;
				}
			}

			if (document?.Root == null || document.Root.Name != "CustomToolDefList")
			{
				document = new XDocument(
					new XDeclaration("1.0", "UTF-8", null),
					new XComment("perforce-xml-version=1.0"),
					new XElement("CustomToolDefList", new XAttribute("varName", "customtooldeflist")));
			}

			XElement list = document.Root!;

			// Replace rather than append, so installing twice does not leave two identical menu entries.
			list.Elements("CustomToolDef")
				.Where(x => String.Equals((string?)x.Element("Definition")?.Element("Name"), name, StringComparison.Ordinal))
				.Remove();

			list.Add(new XElement("CustomToolDef",
				new XElement("Definition",
					new XElement("Name", name),
					new XElement("Command", command),
					new XElement("Arguments", arguments)),
				new XElement("AddToContext", "true")));

			DirectoryReference.CreateDirectory(file.Directory);

			// No byte order mark: P4V writes the other files in ~/.p4qt without one, and XDocument.Save to a
			// path would add one.
			using StreamWriter writer = new StreamWriter(file.FullName, false, new UTF8Encoding(false));
			document.Save(writer);
		}

		static void TryDelete(DirectoryReference dir)
		{
			try
			{
				if (DirectoryReference.Exists(dir))
				{
					Directory.Delete(dir.FullName, true);
				}
			}
			catch (Exception)
			{
				// Left for the caller to fail on if it matters; a stale directory is not fatal on its own.
			}
		}
	}
}
