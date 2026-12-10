// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace AutomationTool
{
	/// <summary>
	/// Lore features that are not source control: the Lore side of the editor, source indexing and BuildGraph preflight entry
	/// points, and the synced-change values. The implementation is registered by the restricted Lore code; Lore.Features throws outside Lore mode.
	/// </summary>
	public interface ILoreFeatures
	{
		/// <summary>The Lore implementation of CommandUtils.SourceControl.</summary>
		ISourceControl SourceControl { get; }

		/// <summary>The Lore branch of the workspace, e.g. main.</summary>
		string Branch { get; }

		/// <summary>The P4-shaped branch of the workspace, e.g. //Fortnite/Main.</summary>
		string DepotBranch { get; }

		string Client { get; }

		/// <summary>The synced change: the mirrored P4 changelist, or the revision number of a Lore-native commit.</summary>
		int Changelist { get; }

		int CodeChangelist { get; }

		/// <summary>The Lore revision number of the synced commit, which Horde identifies it by.</summary>
		int HordeChange { get; }

		/// <summary>The synced change; false when it is not known.</summary>
		bool TryGetChangelist(out int Changelist);

		bool TryGetCodeChangelist(out int CodeChangelist);

		/// <summary>The lore revision spec of a change number, which is a mirrored P4 changelist or a revision number.</summary>
		string GetRevisionSpec(int Change);

		/// <summary>Sets Arguments["PreflightChange"] and the PreflightRevision and PreflightBranch default properties for a Lore preflight.</summary>
		void ApplyBuildGraphDefaults(Dictionary<string, string> Arguments, Dictionary<string, string> DefaultProperties);

		/// <summary>Local paths of the files changed by the job's preflight revision (deletes included). Throws if no preflight is declared.</summary>
		IReadOnlyList<string> GetPreflightFiles();

		/// <summary>
		/// Local paths of the files changed by commit id BaseRevision (a revision signature) and each revision after it
		/// up to the revision of change number Change, as P4's @Min,Max (deletes included). When BaseRevision is not a
		/// first-parent ancestor of Change, its own changes and the files that differ between the two.
		/// </summary>
		IReadOnlyList<string> GetFilesChangedSince(string BaseRevision, int Change);

		/// <summary>Writes the SRCSRV stream for pdbstr, indexing the SourceFiles that Lore tracks at the workspace revision, virtualized with VFSMapping.</summary>
		void WriteSourceIndex(FileReference IniFile, IEnumerable<FileReference> SourceFiles, List<(DirectoryReference Local, DirectoryReference Virtualized)> VFSMapping);

		/// <summary>The source index of the SourceFiles that Lore tracks at the workspace revision, for a custom source-index writer. The fetch command uses the caller's placeholders.</summary>
		LoreSourceIndexInfo GetSourceIndex(IEnumerable<FileReference> SourceFiles, string VFSMapping, string RepositoryPathVariable, string RevisionVariable, string OutputVariable);

		/// <summary>The editor revision-control switches for a run whose changes UAT submits (see BeginEditorChanges).</summary>
		string GetEditorSCCArgs();

		/// <summary>Records the local status of Scopes (default the project's Content, Plugins and Config directories) before an editor run, so SubmitEditorChanges and RevertEditorChanges act only on what the run changed.</summary>
		void BeginEditorChanges(FileReference ProjectFile, IEnumerable<DirectoryReference> Scopes = null);

		/// <summary>Commits the files the editor run changed since BeginEditorChanges to the submit target. Returns the submitted change, 0 if nothing changed or submitting is not allowed.</summary>
		int SubmitEditorChanges(string Description, string WorkspaceName);

		/// <summary>Restores the job workspace for the files the editor run changed since BeginEditorChanges. No-op if nothing was recorded.</summary>
		void RevertEditorChanges();
	}

	/// <summary>The tracked source files at the workspace revision. RepositoryPaths holds the repository path of each indexed file, keyed by its local (virtualized) path.</summary>
	public sealed record LoreSourceIndexInfo(string Revision, string FetchCommand, IReadOnlyDictionary<string, string> RepositoryPaths);

	/// <summary>One NDJSON record of `lore --json` output: {"tagName": Tag, "data": Data}.</summary>
	public readonly record struct LoreRecord(string Tag, JsonElement Data);

	/// <summary>A fileInfo record: Path is repository-relative.</summary>
	public sealed record LoreFileInfo(
		[property: JsonPropertyName("path")] string Path,
		[property: JsonPropertyName("isFile")] bool IsFile,
		[property: JsonPropertyName("isDir")] bool IsDirectory,
		[property: JsonPropertyName("flagModified")] bool IsModified,
		[property: JsonPropertyName("flagDeleted")] bool IsDeleted,
		[property: JsonPropertyName("flagAdded")] bool IsAdded);

	/// <summary>A revisionHistoryEntry or fileHistory record.</summary>
	public sealed record LoreRevisionEntry(
		[property: JsonPropertyName("revisionNumber")] int RevisionNumber,
		[property: JsonPropertyName("revision")] string Signature);

	/// <summary>A revisionInfoDelta record: Action is Lore's word (add, modify, delete, move, ...); FromPath is set for a move; the flags are null when lore leaves them out.</summary>
	public sealed record LoreFileDelta(
		[property: JsonPropertyName("path")] string Path,
		[property: JsonPropertyName("fromPath")] string FromPath,
		[property: JsonPropertyName("action")] string Action,
		[property: JsonPropertyName("flagFile")] bool? IsFile,
		[property: JsonPropertyName("isDir")] bool? IsDirectory);

	/// <summary>A file record of `sync --dry-run` (every record except the closing "complete" one): Path is repository-relative.</summary>
	public sealed record LoreSyncEntry([property: JsonPropertyName("path")] string Path);

	/// <summary>A record whose Action is Lore's word for what happened to a file (add, modify, delete, ...).</summary>
	public sealed record LoreFileAction([property: JsonPropertyName("action")] string Action);

	/// <summary>A repositoryStatusFile record: Type is "file" or "directory".</summary>
	public sealed record LoreStatusFile(
		[property: JsonPropertyName("path")] string Path,
		[property: JsonPropertyName("type")] string Type,
		[property: JsonPropertyName("action")] string Action,
		[property: JsonPropertyName("flagStaged")] bool IsStaged,
		[property: JsonPropertyName("flagDirty")] bool IsDirty);

	/// <summary>A branchInfo record: BranchPoint is all zeros for a branch without one. Parent is the id of the branch it was made from.</summary>
	public sealed record LoreBranchInfo(
		[property: JsonPropertyName("name")] string Name,
		[property: JsonPropertyName("parent")] string Parent,
		[property: JsonPropertyName("branchPoint")] string BranchPoint,
		[property: JsonPropertyName("latest")] string Latest,
		[property: JsonPropertyName("latestRemote")] string LatestRemote);

	/// <summary>A metadata record: the value is {"tagName": "string"|"numeric"|"context", "data": X}.</summary>
	public sealed record LoreMetadata(
		[property: JsonPropertyName("key")] string Key,
		[property: JsonPropertyName("value")] JsonElement Value)
	{
		/// <summary>The value as text, or null.</summary>
		public string Text => Value.ValueKind == JsonValueKind.Object && Value.TryGetProperty("data", out JsonElement Data) ? Data.ToString() : null;
	}

	/// <summary>Parsed output of one `lore --json` invocation.</summary>
	public sealed class LoreResult
	{
		public int ExitCode { get; }

		public string Output { get; }

		public IReadOnlyList<LoreRecord> Records { get; }

		/// <summary>complete.data.status of the last complete record (history and revision info emit two), or -1 if none.</summary>
		public int Status { get; }

		/// <summary>Error message of the last complete record, plus any error log records.</summary>
		public string ErrorMessage { get; }

		public bool Succeeded => ExitCode == 0 && Status == 0;

		/// <summary>One output line: {"tagName": ..., "data": {...}}.</summary>
		sealed record Envelope(
			[property: JsonPropertyName("tagName")] string Tag,
			[property: JsonPropertyName("data")] JsonElement Data);

		sealed record Complete(
			[property: JsonPropertyName("status")] int? Status,
			[property: JsonPropertyName("error")] CompleteError Error);

		sealed record CompleteError([property: JsonPropertyName("message")] string Message);

		sealed record LogEntry(
			[property: JsonPropertyName("level")] string Level,
			[property: JsonPropertyName("message")] string Message);

		internal LoreResult(int ExitCode, string Output)
		{
			this.ExitCode = ExitCode;
			this.Output = Output;
			Status = -1;

			List<LoreRecord> Records = [];
			StringBuilder Errors = new StringBuilder();
			foreach (string RawLine in (Output ?? "").Split('\n'))
			{
				string Line = RawLine.Trim();
				if (Line.Length == 0 || Line[0] != '{')
				{
					continue;
				}
				// Every line lore --json prints that starts with '{' is a JSON record; a malformed one throws
				Envelope Record = JsonSerializer.Deserialize<Envelope>(Line);
				if (Record.Tag == null)
				{
					continue;
				}
				Records.Add(new LoreRecord(Record.Tag, Record.Data));
				if (Record.Tag == "complete")
				{
					Complete Complete = Record.Data.Deserialize<Complete>();
					Status = Complete.Status ?? -1;
					if (!String.IsNullOrEmpty(Complete.Error?.Message))
					{
						Errors.AppendLine(Complete.Error.Message);
					}
				}
				else if (Record.Tag == "log")
				{
					LogEntry Log = Record.Data.Deserialize<LogEntry>();
					if (String.Equals(Log.Level, "error", StringComparison.OrdinalIgnoreCase))
					{
						Errors.AppendLine(Log.Message ?? Record.Data.GetRawText());
					}
				}
			}
			this.Records = Records;
			ErrorMessage = Errors.ToString().Trim();
		}

		/// <summary>The data of every record with this tag, as T.</summary>
		public IReadOnlyList<T> Get<T>(string Tag)
		{
			return Records.Where(x => x.Tag == Tag).Select(x => x.Data.Deserialize<T>()).ToList();
		}

		/// <summary>The data of every object record whose tag is not Tag, as T.</summary>
		public IReadOnlyList<T> GetExcept<T>(string Tag)
		{
			return Records.Where(x => x.Tag != Tag && x.Data.ValueKind == JsonValueKind.Object).Select(x => x.Data.Deserialize<T>()).ToList();
		}

		/// <summary>The data of the first record with this tag, as T, or null.</summary>
		public T First<T>(string Tag) where T : class
		{
			LoreRecord Record = Records.FirstOrDefault(x => x.Tag == Tag);
			return Record.Tag == null ? null : Record.Data.Deserialize<T>();
		}

		/// <summary>Throws the failure of a command (Verb names it) unless it succeeded.</summary>
		public void ThrowIfFailed(string Verb)
		{
			if (!Succeeded)
			{
				throw new AutomationException("lore {0} failed (exit code {1}, status {2}): {3}", Verb, ExitCode, Status, String.IsNullOrEmpty(ErrorMessage) ? Output : ErrorMessage);
			}
		}
	}

	/// <summary>The lore CLI (`lore --json ...`). It runs as a child process, so aborting a step kills it, which Lore handles safely.</summary>
	public static partial class Lore
	{
		static ILoreFeatures FeaturesInstance;

		static partial void CreateFeatures(ref ILoreFeatures Features);

		/// <summary>The Lore features of this run. Throws outside Lore mode.</summary>
		public static ILoreFeatures Features
		{
			get
			{
				if (FeaturesInstance == null)
				{
					if (!CommandUtils.LoreEnabled)
					{
						throw new AutomationException("Lore features are only available in Lore mode");
					}
					ILoreFeatures Created = null;
					CreateFeatures(ref Created);
					FeaturesInstance = Created ?? throw new AutomationException("Lore features are only available in Lore mode");
				}
				return FeaturesInstance;
			}
		}

		/// <summary>
		/// Runs <c>lore --json Args</c> from the workspace root and parses its records. Every argument is quoted, so paths and specs need no care.
		/// Throws if lore fails.
		/// </summary>
		public static LoreResult Run(params string[] Args)
		{
			return Execute(CommandUtils.CmdEnv.LocalRoot, false, false, Args);
		}

		/// <summary>Run that returns a failed result instead of throwing.</summary>
		public static LoreResult TryRun(params string[] Args)
		{
			return Execute(CommandUtils.CmdEnv.LocalRoot, true, false, Args);
		}

		/// <summary>Run from WorkingDir, a directory inside the target workspace (null = the workspace root).</summary>
		public static LoreResult RunIn(string WorkingDir, params string[] Args)
		{
			return Execute(WorkingDir ?? CommandUtils.CmdEnv.LocalRoot, false, false, Args);
		}

		/// <summary>RunIn that returns a failed result instead of throwing.</summary>
		public static LoreResult TryRunIn(string WorkingDir, params string[] Args)
		{
			return Execute(WorkingDir ?? CommandUtils.CmdEnv.LocalRoot, true, false, Args);
		}

		/// <summary>Runs "Verb path..." in chunks so the command line stays short.</summary>
		public static void RunForPaths(string Verb, IEnumerable<string> Paths, string WorkingDir = null)
		{
			List<string> Args = [Verb];
			int Length = 0;
			foreach (string Path in Paths)
			{
				if (Length > 6000)
				{
					RunIn(WorkingDir, [.. Args]);
					Args.RemoveRange(1, Args.Count - 1);
					Length = 0;
				}
				Args.Add(Path);
				Length += Path.Length + 3;
			}
			if (Args.Count > 1)
			{
				RunIn(WorkingDir, [.. Args]);
			}
		}

		/// <summary>lore from PATH, else the engine's own copy for this host, so a workspace without Lore installed still runs it.</summary>
		static readonly Lazy<string> LoreExecutable = new Lazy<string>(FindLoreExecutable);

		static string FindLoreExecutable()
		{
			string ExeName = OperatingSystem.IsWindows() ? "lore.exe" : "lore";
			foreach (string Dir in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
			{
				try
				{
					if (IsExecutable(Path.Combine(Dir.Trim('"'), ExeName)))
					{
						return "lore";
					}
				}
				catch (ArgumentException)
				{
					// A PATH entry with characters a path cannot hold
				}
			}
			string HostDir = GetEngineLoreHostDir();
			if (HostDir == null)
			{
				return "lore";
			}
			FileReference EngineLore = FileReference.Combine(Unreal.EngineDirectory, "Source", "ThirdParty", "Lore", "SDK", "Bin", HostDir, ExeName);
			return FileReference.Exists(EngineLore) ? EngineLore.FullName : "lore";
		}

		/// <summary>The engine ships lore for Windows x64 (which Windows on Arm also runs), Mac arm64 and Linux x64 only.</summary>
		static string GetEngineLoreHostDir()
		{
			Architecture Arch = RuntimeInformation.OSArchitecture;
			if (OperatingSystem.IsWindows())
			{
				return Arch is Architecture.X64 or Architecture.Arm64 ? "Win64" : null;
			}
			if (OperatingSystem.IsMacOS())
			{
				return Arch == Architecture.Arm64 ? "Mac" : null;
			}
			return OperatingSystem.IsLinux() && Arch == Architecture.X64 ? "Linux" : null;
		}

		static bool IsExecutable(string FilePath)
		{
			if (!File.Exists(FilePath))
			{
				return false;
			}
			if (OperatingSystem.IsWindows())
			{
				return true;
			}
			const UnixFileMode AnyExecute = UnixFileMode.UserExecute | UnixFileMode.GroupExecute | UnixFileMode.OtherExecute;
			return (File.GetUnixFileMode(FilePath) & AnyExecute) != 0;
		}

		/// <summary>Runs lore from Root with --repository Root (neither when Root is null or empty). Throws on failure unless AllowFailure. Env is added to the child's environment.</summary>
		internal static LoreResult Execute(string Root, bool AllowFailure, bool AllowSpew, IEnumerable<string> Args, Dictionary<string, string> Env = null)
		{
			string Verb = String.Join(' ', Args);
			List<string> LoreArgs = ["--json", "--non-interactive", "--no-pager", .. Args];
			if (!String.IsNullOrEmpty(Root))
			{
				LoreArgs.Add("--repository");
				LoreArgs.Add(Root);
			}
			Log.Logger.LogDebug("Running: {Lore} {CommandLine}", LoreExecutable.Value, String.Join(' ', LoreArgs.Select(Quote)));

			// ManagedProcess takes the child's whole environment, so overlay Env on ours
			Dictionary<string, string> ChildEnv = new Dictionary<string, string>(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
			foreach (DictionaryEntry Entry in Environment.GetEnvironmentVariables())
			{
				ChildEnv[(string)Entry.Key] = (string)Entry.Value;
			}

			// Windows Horde agents can have the Lore service switched on in their global Lore config with no service executable, and lore
			// then fails every command with "Lore service unavailable". A workspace on disk does not need the service, so run it directly.
			// Not done on Linux: the Linux agents' workspaces only work through the service (direct `repository info` fails there).
			// A workspace the driver mounted with SWFS (LORE_VFS=swfs) has to relay, so it is left alone.
			if (OperatingSystem.IsWindows() && !String.Equals(Environment.GetEnvironmentVariable("LORE_VFS"), "swfs", StringComparison.OrdinalIgnoreCase))
			{
				ChildEnv["LORE_USE_SERVICE"] = "0";
			}

			if (Env != null)
			{
				foreach (KeyValuePair<string, string> Pair in Env)
				{
					ChildEnv[Pair.Key] = Pair.Value;
				}
			}

			string FileName = LoreExecutable.Value;
			string CommandLine = String.Join(' ', LoreArgs.Select(Quote));
			if (!OperatingSystem.IsWindows())
			{
				// ManagedProcess's portable path turns every apostrophe of the command line into a double quote, so no argument may travel on it.
				// A shell reads each one from the environment instead, which keeps apostrophes, quotes, backslashes and spaces as they are.
				for (int Index = 0; Index < LoreArgs.Count; Index++)
				{
					ChildEnv[$"LORE_ARG_{Index}"] = LoreArgs[Index];
				}
				ChildEnv["LORE_EXE"] = FileName;
				FileName = "/bin/sh";
				CommandLine = "-c " + Quote("exec \"$LORE_EXE\" " + String.Join(' ', LoreArgs.Select((_, Index) => $"\"$LORE_ARG_{Index}\"")));
			}

			// lore resolves relative paths against the working directory, not --repository, so run it from the repository root.
			// The process group ends lore with this process; stdout and stderr arrive merged.
			// The null input closes stdin, so lore can never wait on it.
			StringBuilder Output = new StringBuilder();
			int ExitCode;
			using (ManagedProcessGroup Group = new ManagedProcessGroup())
			using (ManagedProcess Process = new ManagedProcess(Group, FileName, CommandLine, String.IsNullOrEmpty(Root) ? null : Root, ChildEnv, null, ProcessPriorityClass.Normal))
			using (StreamReader Reader = new StreamReader(Process.StdOut, Encoding.UTF8))
			{
				string Line;
				while ((Line = Reader.ReadLine()) != null)
				{
					Output.AppendLine(Line);
					if (AllowSpew)
					{
						Log.Logger.LogDebug("{Line}", Line);
					}
				}
				Process.WaitForExit();
				ExitCode = Process.ExitCode;
			}
			LoreResult Result = new LoreResult(ExitCode, Output.ToString());
			if (!AllowFailure)
			{
				Result.ThrowIfFailed(Verb);
			}
			return Result;
		}

		/// <summary>Quotes a command-line argument for the lore CLI the way the Windows argv parser unquotes it.</summary>
		static string Quote(string Arg)
		{
			Arg ??= "";
			StringBuilder Builder = new StringBuilder("\"");
			int Backslashes = 0;
			foreach (char Char in Arg)
			{
				if (Char == '\\')
				{
					Backslashes++;
					continue;
				}
				Builder.Append('\\', Char == '"' ? Backslashes * 2 + 1 : Backslashes);
				Backslashes = 0;
				Builder.Append(Char);
			}
			return Builder.Append('\\', Backslashes * 2).Append('"').ToString();
		}
	}
}
