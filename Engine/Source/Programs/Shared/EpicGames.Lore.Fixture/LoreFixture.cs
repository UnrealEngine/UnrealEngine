// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Lore.Fixture;

/// <summary>
/// A file in the fixture repository at one revision
/// </summary>
/// <param name="Path">Path relative to the workspace root, with forward slashes</param>
/// <param name="Size">Size in bytes</param>
/// <param name="Digest">SHA-256 of the content, upper case hex</param>
/// <param name="Content">Content for small text files, otherwise empty</param>
/// <param name="Executable">Whether the executable bit is set (only checked on Unix)</param>
public record LoreFixtureFile(string Path, long Size, string Digest, string Content, bool Executable);

/// <summary>
/// The files and directories in a workspace synced to one revision
/// </summary>
/// <param name="Branch">Branch name</param>
/// <param name="Number">Revision number on that branch (numbered from 1 per branch, a branch continues the numbering of its parent)</param>
/// <param name="Files">The files that are expected in the workspace, excluding the .lore directory</param>
/// <param name="Directories">The directories that Lore tracks at the revision (relative, forward slashes, no trailing slash), as reported by lore repository dump. A directory stays tracked when its last file is deleted.</param>
public record LoreRevisionSnapshot(string Branch, int Number, List<LoreFixtureFile> Files, List<string> Directories)
{
	/// <summary>
	/// Revision specifier for lore sync and clone
	/// </summary>
	public string Spec => LoreFixture.Spec(Branch, Number);
}

/// <summary>
/// The expected file sets of the fixture repository
/// </summary>
/// <param name="Revisions">All revisions covered</param>
public record LoreSnapshot(List<LoreRevisionSnapshot> Revisions)
{
	public LoreRevisionSnapshot Get(string branch, int number)
	{
		return Revisions.Find(x => x.Branch == branch && x.Number == number)
			?? throw new Exception($"Unable to find revision {LoreFixture.Spec(branch, number)} in snapshot");
	}
}

/// <summary>
/// Description of the seeded repository, and helpers to compare a workspace with it. The history is created
/// by setup.sh:
/// <list type="number">
/// <item>main@1: initial import (main.cpp, main.h, common.h, unused.cpp, Data/data.txt, Source/A/B/c.cpp, Tools/run.sh, Excluded/big.bin)</item>
/// <item>main@2: edit main.cpp</item>
/// <item>main@3: delete unused.cpp</item>
/// <item>main@4: rename common.h to shared.h</item>
/// <item>main@5: edit main.cpp and main.h, add .loreignore (*.tmp, Intermediate/)</item>
/// <item>main@6: .loreignore also ignores Logs/, Tools/run.sh made executable (same content), add empty Data/empty.txt</item>
/// <item>main@7: add Readme.txt</item>
/// <item>main@8: rename Readme.txt to README.txt (case only)</item>
/// <item>preflight@4: branch forked at main@3. Adds Preflight/only.txt, deletes Data/data.txt, renames main.h to main.hpp, edits main.cpp</item>
/// </list>
/// The history is versioned together with the code: when setup.sh changes, rebuild the fixture image and
/// regenerate snapshot.json (see Program.cs).
/// </summary>
public static class LoreFixture
{
	public const string RepositoryName = "horde-fixture-v1";
	public const string MainBranch = "main";
	public const string PreflightBranch = "preflight";
	public const int LastMainRevision = 8;
	public const int PreflightRevision = 4;

	public const string SnapshotJsonFile = "snapshot.json"; // Also referenced in .csproj for inclusion

	private static readonly JsonSerializerOptions s_jsonSerializerOptions = new() { WriteIndented = true };
	private static readonly Lazy<LoreSnapshot> s_snapshot = new(LoadSnapshot);

	public static LoreSnapshot GetSnapshot() => s_snapshot.Value;

	public static string Spec(string branch, int number) => $"{branch}@{number}";

	/// <summary>
	/// All revisions the snapshot covers
	/// </summary>
	public static IEnumerable<(string Branch, int Number)> AllRevisions()
	{
		for (int number = 1; number <= LastMainRevision; number++)
		{
			yield return (MainBranch, number);
		}
		yield return (PreflightBranch, PreflightRevision);
	}

	private static LoreSnapshot LoadSnapshot()
	{
		Assembly assembly = typeof(LoreFixture).Assembly;
		const string ResourceName = "EpicGames.Lore.Fixture." + SnapshotJsonFile;
		using Stream? stream = assembly.GetManifestResourceStream(ResourceName);
		if (stream == null)
		{
			throw new FileNotFoundException($"Embedded resource not found: {ResourceName}");
		}

		LoreSnapshot? snapshot = JsonSerializer.Deserialize<LoreSnapshot>(stream, s_jsonSerializerOptions);
		return snapshot ?? throw new Exception("Unable to JSON deserialize snapshot");
	}

	public static void WriteSnapshot(string path, LoreSnapshot snapshot)
	{
		File.WriteAllText(path, JsonSerializer.Serialize(snapshot, s_jsonSerializerOptions));
	}

	/// <summary>
	/// Lists the files of a workspace, skipping the .lore metadata directory
	/// </summary>
	public static List<LoreFixtureFile> GetLocalFiles(string root)
	{
		List<LoreFixtureFile> files = [];
		EnumerationOptions options = new() { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.None };
		foreach (string absPath in Directory.EnumerateFiles(root, "*", options))
		{
			string path = System.IO.Path.GetRelativePath(root, absPath).Replace('\\', '/');
			if (path.StartsWith(".lore/", StringComparison.Ordinal))
			{
				continue;
			}

			byte[] data = File.ReadAllBytes(absPath);
			string digest = Convert.ToHexString(SHA256.HashData(data));
			string content = IsSmallText(data) ? Encoding.UTF8.GetString(data) : String.Empty;
			bool executable = !OperatingSystem.IsWindows() && (File.GetUnixFileMode(absPath) & UnixFileMode.UserExecute) != 0;
			files.Add(new LoreFixtureFile(path, data.Length, digest, content, executable));
		}
		files.Sort((a, b) => String.CompareOrdinal(a.Path, b.Path));
		return files;
	}

	private static bool IsSmallText(byte[] data) => data.Length <= 4096 && !data.Contains((byte)0);

	/// <summary>
	/// Lists the directories of a workspace (relative, forward slashes, no trailing slash), skipping .lore
	/// </summary>
	public static List<string> GetLocalDirectories(string root)
	{
		EnumerationOptions options = new() { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.None };
		List<string> dirs = [];
		foreach (string absPath in Directory.EnumerateDirectories(root, "*", options))
		{
			string path = System.IO.Path.GetRelativePath(root, absPath).Replace('\\', '/');
			if (path != ".lore" && !path.StartsWith(".lore/", StringComparison.Ordinal))
			{
				dirs.Add(path);
			}
		}
		dirs.Sort(StringComparer.Ordinal);
		return dirs;
	}

	/// <summary>
	/// Lists the directories that Lore tracks at a revision, read from the tree dump of lore repository dump.
	/// Directory nodes are the lines whose path ends in a slash.
	/// </summary>
	public static List<string> ParseTrackedDirectories(string dumpOutput)
	{
		List<string> dirs = [];
		foreach (Match match in Regex.Matches(dumpOutput, @"^(\S.*)/ id \d+ parent \d+ ", RegexOptions.Multiline))
		{
			dirs.Add(match.Groups[1].Value);
		}
		dirs.Sort(StringComparer.Ordinal);
		return dirs;
	}

	/// <summary>
	/// Finds a directory that holds a file but is not in the list of tracked directories, or null if there is none.
	/// A sanity check of the parsed dump output.
	/// </summary>
	public static string? FindMissingParentDirectory(IEnumerable<LoreFixtureFile> files, IReadOnlyCollection<string> directories)
	{
		foreach (LoreFixtureFile file in files)
		{
			for (int i = file.Path.LastIndexOf('/'); i > 0; i = file.Path.LastIndexOf('/', i - 1))
			{
				if (!directories.Contains(file.Path[..i]))
				{
					return file.Path[..i];
				}
			}
		}
		return null;
	}

	/// <summary>
	/// Asserts that the directory contains exactly the files of the revision: same paths, sizes and content
	/// and, on Unix, the same executable bits, and exactly the directories that Lore tracks at the revision (empty ones included).
	/// Anything else in the directory (apart from .lore) fails.
	/// </summary>
	/// <param name="root">Workspace directory</param>
	/// <param name="branch">Branch of the expected revision</param>
	/// <param name="number">Number of the expected revision</param>
	/// <param name="excludedDirectory">Directory (such as "Excluded") whose files are not expected, for a workspace cloned with a view</param>
	/// <param name="log">Receives the expected and actual file lists when they differ; defaults to the console</param>
	public static void AssertWorkspace(string root, string branch, int number, string? excludedDirectory = null, Action<string>? log = null)
	{
		log ??= Console.WriteLine;
		LoreRevisionSnapshot expected = GetSnapshot().Get(branch, number);
		List<LoreFixtureFile> expectedFiles = excludedDirectory == null
			? expected.Files
			: [.. expected.Files.Where(x => !x.Path.StartsWith(excludedDirectory.TrimEnd('/') + "/", StringComparison.Ordinal))];
		List<LoreFixtureFile> actual = GetLocalFiles(root);

		static string Describe(LoreFixtureFile f, bool checkExecutable)
			=> $"{f.Path} | {f.Size} | {f.Digest}{(checkExecutable && f.Executable ? " | x" : String.Empty)}";

		bool checkExecutable = !OperatingSystem.IsWindows();
		List<string> expectedLines = [.. expectedFiles.Select(x => Describe(x, checkExecutable))];
		List<string> actualLines = [.. actual.Select(x => Describe(x, checkExecutable))];
		string? excludedPrefix = excludedDirectory == null ? null : excludedDirectory.TrimEnd('/');
		expectedLines.AddRange(expected.Directories
			.Where(x => excludedPrefix == null || (x != excludedPrefix && !x.StartsWith(excludedPrefix + "/", StringComparison.Ordinal)))
			.Select(x => $"dir {x}"));
		actualLines.AddRange(GetLocalDirectories(root).Select(x => $"dir {x}"));
		if (!expectedLines.SequenceEqual(actualLines))
		{
			log($"Expected files at {expected.Spec} " + new string('-', 60));
			expectedLines.ForEach(log);
			log("Actual files " + new string('-', 60));
			actualLines.ForEach(log);
			Assert.Fail($"Files on disk do not match the files of {expected.Spec}");
		}
	}

	/// <summary>
	/// Finds the lore executable: the LORE_FIXTURE_CLI environment variable (throws FileNotFoundException if it
	/// names a missing file), Tools/{rid} beside the running assembly (where building LoreDriver puts it), then PATH
	/// </summary>
	public static string? FindCli()
	{
		string binaryName = OperatingSystem.IsWindows() ? "lore.exe" : "lore";
		string? fromEnv = Environment.GetEnvironmentVariable(CliEnvVar);
		if (!String.IsNullOrEmpty(fromEnv))
		{
			if (!File.Exists(fromEnv))
			{
				throw new FileNotFoundException($"{CliEnvVar} is set to '{fromEnv}', which does not exist", fromEnv);
			}
			return fromEnv;
		}

		string rid = (OperatingSystem.IsWindows(), OperatingSystem.IsMacOS(), System.Runtime.InteropServices.RuntimeInformation.OSArchitecture) switch
		{
			(true, _, _) => "win-x64",
			(_, true, System.Runtime.InteropServices.Architecture.Arm64) => "osx-arm64",
			(_, true, _) => "osx-x64",
			(_, _, System.Runtime.InteropServices.Architecture.Arm64) => "linux-arm64",
			_ => "linux-x64",
		};

		string beside = System.IO.Path.Combine(AppContext.BaseDirectory, "Tools", rid, binaryName);
		if (File.Exists(beside))
		{
			return beside;
		}

		return (Environment.GetEnvironmentVariable("PATH") ?? String.Empty)
			.Split(System.IO.Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries)
			.Select(x => System.IO.Path.Combine(x, binaryName))
			.FirstOrDefault(File.Exists);
	}

	public const string CliEnvVar = "LORE_FIXTURE_CLI";

	/// <summary>
	/// Deletes a scratch directory. Lore marks some files under .lore read-only, which stops the delete on
	/// Windows. A failure is passed to <paramref name="log" /> and never thrown, so cleanup cannot hide the real result.
	/// </summary>
	public static void TryDeleteDirectory(string dir, Action<string> log)
	{
		try
		{
			if (!Directory.Exists(dir))
			{
				return;
			}
			foreach (string file in Directory.EnumerateFiles(dir, "*", new EnumerationOptions { RecurseSubdirectories = true, AttributesToSkip = FileAttributes.None }))
			{
				FileAttributes attributes = File.GetAttributes(file);
				if ((attributes & FileAttributes.ReadOnly) != 0)
				{
					File.SetAttributes(file, attributes & ~FileAttributes.ReadOnly);
				}
			}
			Directory.Delete(dir, true);
		}
		catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
		{
			log($"Could not delete {dir}: {ex.Message}");
		}
	}

	/// <summary>
	/// Runs the lore CLI (with the environment of this process) and returns its exit code and combined output
	/// </summary>
	public static async Task<(int ExitCode, string Output)> RunCliAsync(string cli, string workingDir, IEnumerable<string> args, CancellationToken cancellationToken = default)
	{
		ProcessStartInfo startInfo = new(cli)
		{
			WorkingDirectory = workingDir,
			RedirectStandardOutput = true,
			RedirectStandardError = true,
			UseShellExecute = false,
		};
		foreach (string arg in args)
		{
			startInfo.ArgumentList.Add(arg);
		}

		using Process process = new() { StartInfo = startInfo };
		StringBuilder output = new();
		object outputLock = new();
		void OnData(object sender, DataReceivedEventArgs e)
		{
			if (e.Data != null)
			{
				lock (outputLock)
				{
					output.AppendLine(e.Data);
				}
			}
		}
		process.OutputDataReceived += OnData;
		process.ErrorDataReceived += OnData;

		process.Start();
		process.BeginOutputReadLine();
		process.BeginErrorReadLine();

		using CancellationTokenSource timeout = CancellationTokenSource.CreateLinkedTokenSource(cancellationToken);
		timeout.CancelAfter(TimeSpan.FromMinutes(5));
		try
		{
			await process.WaitForExitAsync(timeout.Token);
		}
		catch (OperationCanceledException)
		{
			process.Kill(true);
			throw;
		}

		// WaitForExitAsync also waits until the redirected output has been read to the end
		lock (outputLock)
		{
			return (process.ExitCode, output.ToString());
		}
	}
}
