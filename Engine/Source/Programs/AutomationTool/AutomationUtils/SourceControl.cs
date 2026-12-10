// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Text.RegularExpressions;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace AutomationTool
{
	/// <summary>Declares that the command type needs source control, Perforce or Lore. Perforce mode treats it as [RequireP4].</summary>
	public class RequireSourceControlAttribute : RequireP4Attribute
	{
	}

	/// <summary>Declares that the command type does not read the synced change number, in Perforce or Lore mode. Equivalent to [DoesNotNeedP4CL].</summary>
	public class DoesNotNeedSourceControlCLAttribute : DoesNotNeedP4CLAttribute
	{
	}

	/// <summary>How a SourceRevision picks a state of the depot.</summary>
	public enum SourceRevisionKind
	{
		/// <summary>The newest state.</summary>
		Head,
		/// <summary>The newest state at or before a change number.</summary>
		Change,
		/// <summary>The files of a shelved change.</summary>
		Shelf,
		/// <summary>A token a provider handed out in a FileRevision; only that provider reads it back.</summary>
		Native,
	}

	/// <summary>Which state of the depot a read, listing or sync looks at. The default is the head.</summary>
	public readonly record struct SourceRevision(SourceRevisionKind Kind, int Number, string Token)
	{
		public static SourceRevision Head => default;

		/// <summary>The newest state at or before Change; the head when Change is not positive.</summary>
		public static SourceRevision AtChange(int Change) => Change > 0 ? new SourceRevision(SourceRevisionKind.Change, Change, null) : default;

		public static SourceRevision InShelf(int Change) => new SourceRevision(SourceRevisionKind.Shelf, Change, null);

		public static SourceRevision Native(string Token) => new SourceRevision(SourceRevisionKind.Native, 0, Token);

		public override string ToString() => Kind switch
		{
			SourceRevisionKind.Change => "change " + Number.ToString(CultureInfo.InvariantCulture),
			SourceRevisionKind.Shelf => "shelf " + Number.ToString(CultureInfo.InvariantCulture),
			SourceRevisionKind.Native => Token,
			_ => "head",
		};
	}

	/// <summary>What a change did to a file.</summary>
	public enum ChangeAction
	{
		Add,
		Edit,
		Delete,
		Move,
	}

	/// <summary>A file of a change: a depot path and what the change did to it.</summary>
	public sealed record ChangeFile(string Path, ChangeAction Action)
	{
		/// <summary>From the action word of a describe listing (add, edit, delete, move/add, ...); the Lore provider reports the same words.</summary>
		internal static ChangeFile FromActionName(string Path, string ActionName)
		{
			ChangeAction Action = ActionName switch
			{
				"add" or "branch" or "import" => ChangeAction.Add,
				"delete" or "move/delete" or "purge" or "archive" => ChangeAction.Delete,
				"move/add" => ChangeAction.Move,
				_ => ChangeAction.Edit,
			};
			return new ChangeFile(Path, Action);
		}
	}

	/// <summary>One change (or shelf). Id is the number text; Files is filled by GetChange only.</summary>
	public sealed record ChangeInfo(string Id, string User, string Email, string Description, IReadOnlyList<ChangeFile> Files, bool IsShelf);

	/// <summary>One revision of a file. Revision reads it when passed with the file's path.</summary>
	public sealed record FileRevision(SourceRevision Revision, string Description, string User, DateTime Time);

	/// <summary>Where and how CommitFiles commits; a provider ignores the fields that mean nothing to it.</summary>
	public sealed class CommitOptions
	{
		/// <summary>Target stream and legacy branch; they only count together with Workspace.</summary>
		public string Stream { get; init; }

		public string Branch { get; init; }

		/// <summary>Name of a temporary workspace to commit from, rooted at RootDir; null commits from the current workspace.</summary>
		public string Workspace { get; init; }

		public DirectoryReference RootDir { get; init; }

		/// <summary>A file type for every file, or a "&lt;type&gt; &lt;pattern&gt;;..." map; Lore only acts on +x.</summary>
		public string FileType { get; init; }

		public string TypeMap { get; init; }

		public bool RevertUnchanged { get; init; }

		/// <summary>Commits a path that is missing locally as a delete of that file, or of that directory's tracked files. Otherwise such a path is skipped.</summary>
		public bool DeleteMissing { get; init; }

		public bool Force { get; init; }

		public bool Verbose { get; init; }
	}

	/// <summary>
	/// Version control as the build scripts need it. Paths are depot paths (//Depot/Stream/dir/file); a listing path may use the "..." and "*" wildcards.
	/// </summary>
	public interface ISourceControl
	{
		/// <summary>
		/// Commits the local state of Paths: files, directories, and (only with Options.DeleteMissing) missing paths as deletes.
		/// Null when there is nothing to commit. Throws when committing is not allowed (no -submit) and when the commit fails; a failed commit leaves nothing pending.
		/// </summary>
		int? CommitFiles(IReadOnlyCollection<string> Paths, string Description, CommitOptions Options = null);

		/// <summary>Restores local files or directories to the workspace revision and drops any pending state.</summary>
		void RevertFiles(IReadOnlyCollection<string> Paths);

		/// <summary>Writes the file at Rev to LocalFile. Throws if it does not exist.</summary>
		void ReadFile(string DepotPath, string LocalFile, SourceRevision Rev = default);

		/// <summary>The text of the file at Rev; a missing file throws in Perforce mode and reads as "" in Lore mode.</summary>
		string ReadText(string DepotPath, SourceRevision Rev = default);

		/// <summary>The existing files matching DepotPattern at Rev, as depot paths.</summary>
		IReadOnlyList<string> ListFiles(string DepotPattern, SourceRevision Rev = default);

		bool FileExists(string DepotPath, SourceRevision Rev = default);

		/// <summary>Brings the local files of DepotPath to Rev (Lore: files of the job's branch only).</summary>
		void Sync(string DepotPath, SourceRevision Rev = default);

		/// <summary>The change or shelf that Rev names (SourceRevision.AtChange or InShelf), with its files.</summary>
		ChangeInfo GetChange(SourceRevision Rev);

		/// <summary>
		/// Submitted changes touching DepotPath, newest first. MaxCount 0 = all; FirstChange and LastChange (0 = unbounded) keep the changes
		/// numbered within them; AtOrBefore keeps those at or before that time (DepotPath then names a stream root) and excludes the change range.
		/// </summary>
		IReadOnlyList<ChangeInfo> GetChanges(string DepotPath, int MaxCount = 0, int FirstChange = 0, int LastChange = 0, DateTime? AtOrBefore = null);

		/// <summary>Revisions of one file, newest first; MaxCount 0 = all.</summary>
		IReadOnlyList<FileRevision> GetFileHistory(string DepotPath, int MaxCount);
	}

	/// <summary>The Perforce provider.</summary>
	public sealed class P4SourceControl : ISourceControl
	{
		static ILogger Logger => Log.Logger;

		static P4Connection P4 => CommandUtils.P4;

		/// <summary>A path as a quoted p4 file argument; a directory covers everything below it.</summary>
		static string ToFileArg(string Path)
		{
			return String.Format("\"{0}\"", CommandUtils.DirectoryExists(Path) ? CommandUtils.CombinePaths(Path, "...") : Path);
		}

		/// <summary>The p4 selector that picks Rev, appended to a depot path.</summary>
		static string ToSelector(SourceRevision Rev)
		{
			return Rev.Kind switch
			{
				SourceRevisionKind.Change => "@" + Rev.Number.ToString(CultureInfo.InvariantCulture),
				SourceRevisionKind.Shelf => "@=" + Rev.Number.ToString(CultureInfo.InvariantCulture),
				SourceRevisionKind.Native => Rev.Token,
				_ => "",
			};
		}

		/// <summary>A p4 path argument, quoted: the path with its selector appended.</summary>
		static string ToSpecArg(string DepotPath, string Selector = "")
		{
			return String.Format("\"{0}{1}\"", DepotPath, Selector);
		}

		public int? CommitFiles(IReadOnlyCollection<string> Paths, string Description, CommitOptions Options = null)
		{
			if (!CommandUtils.CanCommit(Paths.Count))
			{
				return null;
			}
			Options ??= new CommitOptions();

			P4Connection SubmitP4 = P4;
			string TempClientName = null;
			int NewCl = 0;
			try
			{
				// Get the connection that we're going to submit with
				if (Options.Workspace != null)
				{
					// Create a brand new workspace
					P4ClientInfo Client = new P4ClientInfo();
					Client.Owner = CommandUtils.P4Env.User;
					Client.Host = Unreal.MachineName;
					Client.RootPath = Options.RootDir?.FullName ?? Unreal.RootDirectory.FullName;
					Client.Name = $"{Options.Workspace}_{Regex.Replace(Client.Host, "[^a-zA-Z0-9]", "-")}_{ContentHash.MD5((CommandUtils.P4Env.ServerAndPort ?? "").ToUpperInvariant())}";
					Client.Options = P4ClientOption.NoAllWrite | P4ClientOption.Clobber | P4ClientOption.NoCompress | P4ClientOption.Unlocked | P4ClientOption.NoModTime | P4ClientOption.RmDir;
					Client.LineEnd = P4LineEnd.Local;
					if (!String.IsNullOrEmpty(Options.Branch))
					{
						Client.View.Add(new KeyValuePair<string, string>($"{Options.Branch}/...", $"/..."));
					}
					else
					{
						Client.Stream = Options.Stream ?? CommandUtils.P4Env.Branch;
					}
					P4.CreateClient(Client, AllowSpew: Options.Verbose);

					// Create a new connection for it
					SubmitP4 = new P4Connection(Client.Owner, Client.Name);
					TempClientName = Client.Name;
				}

				// Create a new changelist for it
				NewCl = SubmitP4.CreateChange(Description: Description.Replace("\\n", "\n", StringComparison.Ordinal));
				foreach (string Path in Paths)
				{
					OpenForCommit(SubmitP4, NewCl, Path, Options);
				}

				// Revert any unchanged files
				if (Options.RevertUnchanged)
				{
					SubmitP4.RevertUnchanged(NewCl);
				}
				if (SubmitP4.TryDeleteEmptyChange(NewCl))
				{
					Logger.LogInformation("No files to submit; ignored.");
					DeleteTempClient(TempClientName, Options);
					return null;
				}

				// Submit it
				SubmitP4.Submit(NewCl, out int SubmittedCl, Force: Options.Force);
				if (SubmittedCl <= 0)
				{
					throw new AutomationException("Submit failed.");
				}

				DeleteTempClient(TempClientName, Options);
				Logger.LogInformation("Submitted in changelist {SubmittedCL}", SubmittedCl);
				return SubmittedCl;
			}
			catch (P4Exception ex)
			{
				AbandonCommit(SubmitP4, NewCl, TempClientName, Options);
				Logger.LogError(KnownLogEvents.Systemic_Perforce, "{Message}", ex.Message);
				throw new AutomationException(ex.ErrorCode, ex, "{0}", ex.Message) { OutputFormat = AutomationExceptionOutputFormat.Silent };
			}
			catch (AutomationException)
			{
				AbandonCommit(SubmitP4, NewCl, TempClientName, Options);
				throw;
			}
		}

		/// <summary>Reverts and deletes the changelist of a failed commit, so no pending changelist or open file is left behind, then drops the temporary client.</summary>
		static void AbandonCommit(P4Connection SubmitP4, int Cl, string TempClientName, CommitOptions Options)
		{
			try
			{
				if (Cl > 0 && SubmitP4.ChangeExists(Cl, out bool bPending, AllowSpew: Options.Verbose) && bPending)
				{
					SubmitP4.DeleteChange(Cl, AllowSpew: Options.Verbose);
				}
			}
			catch (P4Exception ex)
			{
				Logger.LogWarning("Could not clean up changelist {Cl} after the failed commit: {Message}", Cl, ex.Message);
			}
			DeleteTempClient(TempClientName, Options);
		}

		/// <summary>Deletes the temporary client that CommitFiles created for Options.Workspace. A client that cannot be deleted is only reported: the commit is already decided.</summary>
		static void DeleteTempClient(string ClientName, CommitOptions Options)
		{
			if (ClientName == null)
			{
				return;
			}
			try
			{
				P4.DeleteClient(ClientName, AllowSpew: Options.Verbose);
			}
			catch (P4Exception ex)
			{
				Logger.LogWarning("Could not delete temporary client {Client}: {Message}", ClientName, ex.Message);
			}
		}

		/// <summary>Makes the local state of Path the opened state in Cl: the local files are what gets submitted, whatever the have table says.</summary>
		static void OpenForCommit(P4Connection SubmitP4, int Cl, string Path, CommitOptions Options)
		{
			bool bDirectory = CommandUtils.DirectoryExists(Path);

			// A path that is gone locally is only committed when the caller asks for deletes: it is a delete of a file or of a whole directory tree, so it is matched as both
			bool bMissing = !bDirectory && !CommandUtils.FileExists(Path);
			if (bMissing && !Options.DeleteMissing)
			{
				Logger.LogWarning("{Path} does not exist locally; not committed (CommitOptions.DeleteMissing is not set).", Path);
				return;
			}
			string FileArg = bMissing ? String.Format("\"{0}\" \"{1}\"", Path, CommandUtils.CombinePaths(Path, "...")) : ToFileArg(Path);
			SubmitP4.Revert(String.Format("-k {0}", FileArg), AllowSpew: Options.Verbose);
			SubmitP4.Sync(String.Format("-k {0}", FileArg), AllowSpew: Options.Verbose);
			if (bDirectory || bMissing)
			{
				SubmitP4.Reconcile(Cl, FileArg, AllowSpew: Options.Verbose);
			}
			else
			{
				SubmitP4.Add(Cl, FileArg);
				SubmitP4.Edit(Cl, FileArg, AllowSpew: Options.Verbose);
			}
			if (Options.FileType != null && !bMissing)
			{
				IEnumerable<string> Files = bDirectory ? CommandUtils.FindFiles("*", true, Path) : new[] { Path };
				foreach (string File in Files)
				{
					SubmitP4.P4(String.Format("reopen -t \"{0}\" \"{1}\"", Options.FileType, File), AllowSpew: Options.Verbose);
				}
			}
		}

		public void RevertFiles(IReadOnlyCollection<string> Paths)
		{
			foreach (string Path in Paths)
			{
				string Spec = CommandUtils.DirectoryExists(Path) ? CommandUtils.CombinePaths(Path, "...") : Path;
				P4.Revert(ToSpecArg(Spec));
				P4.Sync(String.Format("-f {0}", ToSpecArg(Spec + "#have")));
			}
		}

		public void ReadFile(string DepotPath, string LocalFile, SourceRevision Rev = default)
		{
			P4.PrintToFile(ToSpecArg(DepotPath, ToSelector(Rev)), LocalFile, AllowSpew: false);
		}

		public string ReadText(string DepotPath, SourceRevision Rev = default)
		{
			return P4.Print(ToSpecArg(DepotPath, ToSelector(Rev)), AllowSpew: false);
		}

		public IReadOnlyList<string> ListFiles(string DepotPattern, SourceRevision Rev = default)
		{
			// P4Connection.P4 passes a command line containing '*' through a -x file, where quotes would reach p4 literally
			string Spec = DepotPattern + ToSelector(Rev);
			return P4.Files(Spec.Contains('*') ? Spec : ToSpecArg(DepotPattern, ToSelector(Rev)));
		}

		public bool FileExists(string DepotPath, SourceRevision Rev = default)
		{
			return P4.FileExistsInDepot(DepotPath + ToSelector(Rev));
		}

		public void Sync(string DepotPath, SourceRevision Rev = default)
		{
			P4.Sync(ToSpecArg(DepotPath, ToSelector(Rev)));
		}

		public ChangeInfo GetChange(SourceRevision Rev)
		{
			bool bShelf = Rev.Kind == SourceRevisionKind.Shelf;
			if (!bShelf && Rev.Kind != SourceRevisionKind.Change)
			{
				throw new AutomationException("{0} does not name a change or a shelf.", Rev);
			}
			if (!P4.DescribeChangelist(Rev.Number, out P4Connection.DescribeRecord Record, AllowSpew: false, bShelvedFiles: bShelf))
			{
				throw new AutomationException("{0} was not found.", Rev);
			}
			List<ChangeFile> Files = Record.Files.Select(x => ChangeFile.FromActionName(x.File, x.ChangeType)).ToList();
			return new ChangeInfo(Rev.Number.ToString(CultureInfo.InvariantCulture), Record.User, Record.UserEmail, Record.Summary, Files, bShelf);
		}

		public IReadOnlyList<ChangeInfo> GetChanges(string DepotPath, int MaxCount = 0, int FirstChange = 0, int LastChange = 0, DateTime? AtOrBefore = null)
		{
			string Selector = "";
			if (AtOrBefore.HasValue)
			{
				if (FirstChange > 0 || LastChange > 0)
				{
					throw new AutomationException("A time cannot be combined with a change range.");
				}
				Selector = "@" + AtOrBefore.Value.ToLocalTime().ToString("yyyy/MM/dd:HH:mm:ss", CultureInfo.InvariantCulture);
			}
			else if (FirstChange > 0)
			{
				Selector = String.Format(CultureInfo.InvariantCulture, "@{0},{1}", FirstChange, LastChange > 0 ? LastChange.ToString(CultureInfo.InvariantCulture) : "@now");
			}
			else if (LastChange > 0)
			{
				Selector = String.Format(CultureInfo.InvariantCulture, "@{0}", LastChange);
			}
			string MaxArg = MaxCount > 0 ? String.Format(CultureInfo.InvariantCulture, "-m {0} ", MaxCount) : "";
			if (!P4.Changes(out List<P4Connection.ChangeRecord> Records, String.Format("-s submitted {0}{1}", MaxArg, ToSpecArg(DepotPath, Selector)), AllowSpew: false, LongComment: true))
			{
				throw new AutomationException("p4 changes failed for {0}{1}.", DepotPath, Selector);
			}
			return Records.Select(x => new ChangeInfo(x.CL.ToString(CultureInfo.InvariantCulture), x.User, x.UserEmail, x.Summary, [], false)).ToList();
		}

		public IReadOnlyList<FileRevision> GetFileHistory(string DepotPath, int MaxCount)
		{
			return P4.FileLog(MaxCount, P4FileLogOptions.FullDescriptions, DepotPath)
				.SelectMany(x => x.Revisions)
				.Where(x => x.Action != P4Action.Purge)
				.Select(x => new FileRevision(SourceRevision.Native("#" + x.RevisionNumber.ToString(CultureInfo.InvariantCulture)), x.Description, x.UserName, x.DateTime))
				.ToList();
		}
	}

	public partial class CommandUtils
	{
		static ISourceControl SourceControlProvider;

		/// <summary>True if Lore mode was detected.</summary>
		public static bool LoreEnabled { get; internal set; }

		/// <summary>The version-control switch for child UAT / BuildGraph command lines: "-lore" in Lore mode, else "-p4".</summary>
		public static string VcsArg => LoreEnabled ? "-lore" : "-p4";

		/// <summary>The P4-shaped branch of this workspace (e.g. //Fortnite/Main).</summary>
		public static string CurrentDepotBranch => LoreEnabled ? Lore.Features.DepotBranch : P4Env.Branch;

		/// <summary>The workspace/client name.</summary>
		public static string CurrentClient => LoreEnabled ? Lore.Features.Client : P4Env.Client;

		/// <summary>The synced change: in Lore mode the mirrored P4 changelist, or the revision number of a Lore-native commit.</summary>
		public static int CurrentChangelist => LoreEnabled ? Lore.Features.Changelist : P4Env.Changelist;

		/// <summary>The number Horde identifies the synced commit by: the Lore revision number in Lore mode (not the mirrored P4 changelist). Use it for Horde CommitIds.</summary>
		public static int CurrentHordeChange => LoreEnabled ? Lore.Features.HordeChange : P4Env.Changelist;

		/// <summary>The synced code change.</summary>
		public static int CurrentCodeChangelist => LoreEnabled ? Lore.Features.CodeChangelist : P4Env.CodeChangelist;

		/// <summary>The synced change. False when Lore is off or the change is not known.</summary>
		public static bool TryGetLoreChangelist(out int Changelist)
		{
			Changelist = 0;
			return LoreEnabled && Lore.Features.TryGetChangelist(out Changelist);
		}

		/// <summary>The synced code change. False when Lore is off or the change is not known.</summary>
		public static bool TryGetLoreCodeChangelist(out int CodeChangelist)
		{
			CodeChangelist = 0;
			return LoreEnabled && Lore.Features.TryGetCodeChangelist(out CodeChangelist);
		}

		/// <summary>The change number the workspace is synced to: the mirrored Lore changelist, else uebp_CL (which Perforce mode exports). False if none is known.</summary>
		public static bool TryGetCurrentChange(out int Change)
		{
			return TryGetLoreChangelist(out Change) || (Int32.TryParse(GetEnvVar(EnvVarNames.Changelist), out Change) && Change > 0);
		}

		/// <summary>TryGetCurrentChange that throws if no change number is known.</summary>
		public static int GetCurrentChange()
		{
			return TryGetCurrentChange(out int Change) ? Change : throw new AutomationException("Unknown changelist. Please run with -P4 or -Lore, or set {0}.", EnvVarNames.Changelist);
		}

		/// <summary>
		/// The path to give ISourceControl for a local file under the workspace root. In Lore mode that is CurrentDepotBranch plus the path relative to the root.
		/// In Perforce mode it is the local path itself, which p4 resolves through the client view; the branch path would not resolve on a virtual stream.
		/// </summary>
		public static string GetCurrentDepotPath(string LocalFile)
		{
			if (!LoreEnabled)
			{
				return LocalFile;
			}
			return CurrentDepotBranch + "/" + new FileReference(LocalFile).MakeRelativeTo(new DirectoryReference(CmdEnv.LocalRoot)).Replace('\\', '/');
		}

		/// <summary>The version control of this run: the Lore provider in Lore mode, else Perforce.</summary>
		public static ISourceControl SourceControl => SourceControlProvider ??= LoreEnabled ? Lore.Features.SourceControl : new P4SourceControl();

		/// <summary>False, with the reason logged, when there is nothing to commit. Throws when submitting is not allowed.</summary>
		internal static bool CanCommit(int PathCount)
		{
			if (PathCount == 0)
			{
				Logger.LogInformation("No files to submit.");
				return false;
			}
			if (!AllowSubmit)
			{
				throw new AutomationException("{0} is not allowed currently. Please use the -Submit switch to override that.", LoreEnabled ? "Committing to Lore" : "Submit");
			}
			return true;
		}
	}
}
