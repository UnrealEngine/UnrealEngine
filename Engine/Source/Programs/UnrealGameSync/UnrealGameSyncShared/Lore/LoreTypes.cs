// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Text.Json;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// One event from the Lore CLI's machine-readable output (<c>lore --json</c>): one JSON object per line, of the form
	/// <c>{"tagName": "...", "data": {...}}</c>.
	/// </summary>
	public sealed class LoreEvent
	{
		/// <summary>
		/// Event type, eg. "revisionHistoryEntry", "metadata", "revisionSyncProgress", "complete"
		/// </summary>
		public string TagName { get; }

		/// <summary>
		/// Event payload
		/// </summary>
		public JsonElement Data { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreEvent(string tagName, JsonElement data)
		{
			TagName = tagName;
			Data = data;
		}

		/// <summary>
		/// Parses one line of output. Returns null for lines that are not events (eg. plain text warnings).
		/// </summary>
		public static LoreEvent? TryParse(string line)
		{
			if (line.Length == 0 || line[0] != '{')
			{
				return null;
			}

			try
			{
				using JsonDocument document = JsonDocument.Parse(line);
				JsonElement root = document.RootElement;
				if (root.ValueKind == JsonValueKind.Object && root.TryGetProperty("tagName", out JsonElement tagName) && tagName.ValueKind == JsonValueKind.String)
				{
					JsonElement data = root.TryGetProperty("data", out JsonElement value) ? value.Clone() : default;
					return new LoreEvent(tagName.GetString()!, data);
				}
			}
			catch (JsonException)
			{
			}
			return null;
		}

		/// <summary>
		/// Gets a string property of the payload, or null
		/// </summary>
		public string? GetString(string name) => GetString(Data, name);

		/// <summary>
		/// Gets an integer property of the payload
		/// </summary>
		public long GetInt64(string name, long defaultValue = 0) => GetInt64(Data, name, defaultValue);

		/// <summary>
		/// Gets a boolean property of the payload; Lore writes some flags as 0/1 numbers
		/// </summary>
		public bool GetBoolean(string name) => GetBoolean(Data, name);

		internal static string? GetString(JsonElement element, string name)
		{
			if (element.ValueKind == JsonValueKind.Object && element.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.String)
			{
				return value.GetString();
			}
			return null;
		}

		internal static long GetInt64(JsonElement element, string name, long defaultValue = 0)
		{
			if (element.ValueKind == JsonValueKind.Object && element.TryGetProperty(name, out JsonElement value) && value.ValueKind == JsonValueKind.Number && value.TryGetInt64(out long result))
			{
				return result;
			}
			return defaultValue;
		}

		internal static bool GetBoolean(JsonElement element, string name)
		{
			if (element.ValueKind == JsonValueKind.Object && element.TryGetProperty(name, out JsonElement value))
			{
				switch (value.ValueKind)
				{
					case JsonValueKind.True:
						return true;
					case JsonValueKind.Number:
						return value.TryGetInt64(out long number) && number != 0;
				}
			}
			return false;
		}

		/// <inheritdoc/>
		public override string ToString() => $"{TagName} {Data}";
	}

	/// <summary>
	/// A revision as reported by <c>lore history</c> or <c>lore revision info</c>
	/// </summary>
	public sealed class LoreRevision
	{
		/// <summary>
		/// Metadata key holding the Perforce changelist number on revisions written by a Perforce mirror
		/// </summary>
		public const string ChangelistKey = "p4-changelist";

		/// <summary>
		/// Revision signature (hash); the identifier to pass to sync, diff, etc.
		/// </summary>
		public string Signature { get; }

		/// <summary>
		/// Per-branch revision number
		/// </summary>
		public long Number { get; }

		/// <summary>
		/// Parent revision signatures (all-zero placeholders removed)
		/// </summary>
		public IReadOnlyList<string> Parents { get; }

		/// <summary>
		/// Revision metadata, with values converted to strings
		/// </summary>
		public Dictionary<string, string> Metadata { get; } = new Dictionary<string, string>(StringComparer.Ordinal);

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreRevision(string signature, long number, IReadOnlyList<string> parents)
		{
			Signature = signature;
			Number = number;
			Parents = parents;
		}

		/// <summary>
		/// The Perforce changelist this revision mirrors, if any
		/// </summary>
		public int? Changelist => Metadata.TryGetValue(ChangelistKey, out string? value) && Int32.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out int change) ? change : null;

		/// <summary>
		/// Time the revision was committed to Lore (for mirrored revisions this is the mirror's commit time, shortly after the P4 submit)
		/// </summary>
		public DateTime? CommitTimeUtc => Metadata.TryGetValue("timestamp", out string? value) && Int64.TryParse(value, NumberStyles.None, CultureInfo.InvariantCulture, out long ms) ? DateTime.UnixEpoch.AddMilliseconds(ms) : null;

		/// <summary>
		/// Revision message (for mirrored revisions, the P4 description)
		/// </summary>
		public string? Message => Metadata.TryGetValue("message", out string? value) ? value : null;

		/// <summary>
		/// Creates a revision from a revisionHistoryEntry or revisionInfo event
		/// </summary>
		public static LoreRevision FromEvent(LoreEvent ev)
		{
			List<string> parents = new List<string>();
			if (ev.Data.ValueKind == JsonValueKind.Object && ev.Data.TryGetProperty("parent", out JsonElement parentArray) && parentArray.ValueKind == JsonValueKind.Array)
			{
				foreach (JsonElement parent in parentArray.EnumerateArray())
				{
					string? signature = parent.GetString();
					if (!String.IsNullOrEmpty(signature) && !IsZeroSignature(signature))
					{
						parents.Add(signature);
					}
				}
			}
			return new LoreRevision(ev.GetString("revision") ?? String.Empty, ev.GetInt64("revisionNumber"), parents);
		}

		/// <summary>
		/// Adds the value of a metadata event to this revision
		/// </summary>
		public void AddMetadata(LoreEvent ev)
		{
			string? key = ev.GetString("key");
			if (key != null && ev.Data.TryGetProperty("value", out JsonElement value) && value.ValueKind == JsonValueKind.Object && value.TryGetProperty("data", out JsonElement data))
			{
				Metadata[key] = data.ValueKind == JsonValueKind.String ? data.GetString()! : data.GetRawText();
			}
		}

		/// <summary>
		/// Tests whether a signature is the all-zero placeholder Lore uses for "none"
		/// </summary>
		public static bool IsZeroSignature(string signature)
		{
			foreach (char character in signature)
			{
				if (character != '0' && character != '-')
				{
					return false;
				}
			}
			return true;
		}

		/// <inheritdoc/>
		public override string ToString() => Changelist.HasValue ? $"{Number} (CL {Changelist}) {Signature}" : $"{Number} {Signature}";
	}

	/// <summary>
	/// How a path differs between two revisions
	/// </summary>
	public enum LoreChangeKind
	{
		/// <summary>
		/// Present only in the target revision
		/// </summary>
		Added,

		/// <summary>
		/// Present in both with different content
		/// </summary>
		Modified,

		/// <summary>
		/// Present only in the source revision
		/// </summary>
		Deleted,

		/// <summary>
		/// Moved from another path (see <see cref="LoreDiffEntry.FromPath"/>)
		/// </summary>
		Moved,
	}

	/// <summary>
	/// One changed path from <c>lore revision diff</c> (revisionDiffFile events). Diffs are restricted to the instance's view.
	/// </summary>
	public sealed class LoreDiffEntry
	{
		/// <summary>
		/// Repository-relative path, with forward slashes
		/// </summary>
		public string Path { get; }

		/// <summary>
		/// Kind of change
		/// </summary>
		public LoreChangeKind Kind { get; }

		/// <summary>
		/// Whether the path is a file (rather than a directory) in the revision where it exists
		/// </summary>
		public bool IsFile { get; }

		/// <summary>
		/// Source path for moves
		/// </summary>
		public string? FromPath { get; }

		/// <summary>
		/// Raw action reported by Lore ("add", "keep", "delete", ...)
		/// </summary>
		public string Action { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreDiffEntry(string path, LoreChangeKind kind, bool isFile, string? fromPath, string action)
		{
			Path = path;
			Kind = kind;
			IsFile = isFile;
			FromPath = fromPath;
			Action = action;
		}

		/// <summary>
		/// Creates an entry from a revisionDiffFile event
		/// </summary>
		public static LoreDiffEntry FromEvent(LoreEvent ev)
		{
			string action = ev.GetString("action") ?? String.Empty;
			bool oldIsFile = ev.GetBoolean("oldIsFile");
			bool newIsFile = ev.GetBoolean("newIsFile");
			string? fromPath = ev.GetString("fromPath");
			if (String.IsNullOrEmpty(fromPath))
			{
				fromPath = null;
			}

			LoreChangeKind kind;
			if (fromPath != null)
			{
				kind = LoreChangeKind.Moved;
			}
			else if (action.Equals("add", StringComparison.OrdinalIgnoreCase))
			{
				kind = LoreChangeKind.Added;
			}
			else if (action.Equals("delete", StringComparison.OrdinalIgnoreCase) || action.Equals("remove", StringComparison.OrdinalIgnoreCase))
			{
				kind = LoreChangeKind.Deleted;
			}
			else
			{
				kind = LoreChangeKind.Modified;
			}

			bool isFile = (kind == LoreChangeKind.Deleted) ? oldIsFile : newIsFile;
			return new LoreDiffEntry(ev.GetString("path") ?? String.Empty, kind, isFile, fromPath, action);
		}

		/// <inheritdoc/>
		public override string ToString() => $"{Kind} {Path}";
	}

	/// <summary>
	/// One path from <c>lore revision info --delta</c> (revisionInfoDelta events): the change a revision made relative to its parent, for the whole repository
	/// </summary>
	public sealed class LoreDeltaEntry
	{
		/// <summary>
		/// Repository-relative path
		/// </summary>
		public string Path { get; }

		/// <summary>
		/// Size in bytes (for directories, the total size below)
		/// </summary>
		public long Size { get; }

		/// <summary>
		/// Raw action reported by Lore
		/// </summary>
		public string Action { get; }

		/// <summary>
		/// Whether this is a file rather than a directory
		/// </summary>
		public bool IsFile { get; }

		/// <summary>
		/// Previous path of a moved entry, or null
		/// </summary>
		public string? FromPath { get; }

		/// <summary>
		/// Constructor
		/// </summary>
		public LoreDeltaEntry(string path, long size, string action, bool isFile, string? fromPath = null)
		{
			Path = path;
			Size = size;
			Action = action;
			IsFile = isFile;
			FromPath = String.IsNullOrEmpty(fromPath) ? null : fromPath;
		}

		/// <summary>
		/// Creates an entry from a revisionInfoDelta event
		/// </summary>
		public static LoreDeltaEntry FromEvent(LoreEvent ev) => new LoreDeltaEntry(ev.GetString("path") ?? String.Empty, ev.GetInt64("size"), ev.GetString("action") ?? String.Empty, ev.GetBoolean("flagFile"), ev.GetString("fromPath"));

		/// <inheritdoc/>
		public override string ToString() => $"{Action} {Path}";
	}

	/// <summary>
	/// A difference between the files on disk and the instance's revision, from a repositoryStatusFile event of 'lore status --scan'
	/// </summary>
	/// <param name="Path">Repository-relative path</param>
	/// <param name="Action">"keep" (modified), "add" (not in the revision) or "delete" (missing from disk)</param>
	/// <param name="IsFile">Whether this is a file rather than a directory</param>
	public record class LoreStatusEntry(string Path, string Action, bool IsFile)
	{
		/// <summary>
		/// Modified action
		/// </summary>
		public const string Modified = "keep";

		/// <summary>
		/// Untracked action
		/// </summary>
		public const string Untracked = "add";

		/// <summary>
		/// Missing action
		/// </summary>
		public const string Missing = "delete";

		/// <summary>
		/// Creates an entry from a repositoryStatusFile event
		/// </summary>
		public static LoreStatusEntry FromEvent(LoreEvent ev) => new LoreStatusEntry(ev.GetString("path") ?? String.Empty, ev.GetString("action") ?? String.Empty, String.Equals(ev.GetString("type"), "file", StringComparison.Ordinal));
	}

	/// <summary>
	/// Progress of a clone or sync, from repositoryCloneProgress / revisionSyncProgress events
	/// </summary>
	public sealed class LoreProgress
	{
		/// <summary>
		/// Files written so far (updates for a sync, completed files for a clone)
		/// </summary>
		public long Files { get; init; }

		/// <summary>
		/// Total files to write, once discovery is complete
		/// </summary>
		public long TotalFiles { get; init; }

		/// <summary>
		/// Files deleted so far (sync only)
		/// </summary>
		public long Deletes { get; init; }

		/// <summary>
		/// Total files to delete (sync only)
		/// </summary>
		public long TotalDeletes { get; init; }

		/// <summary>
		/// Files whose local changes were merged automatically (sync only)
		/// </summary>
		public long Automerges { get; init; }

		/// <summary>
		/// Files with conflicting local changes (sync only)
		/// </summary>
		public long Conflicts { get; init; }

		/// <summary>
		/// Bytes written or transferred so far
		/// </summary>
		public long Bytes { get; init; }

		/// <summary>
		/// Total bytes, once discovery is complete
		/// </summary>
		public long TotalBytes { get; init; }

		/// <summary>
		/// Whether Lore has finished working out what needs to change; totals are partial until then
		/// </summary>
		public bool DiscoveryComplete { get; init; }

		/// <summary>
		/// Creates a progress record from a progress event, or returns null for other events
		/// </summary>
		public static LoreProgress? FromEvent(LoreEvent ev)
		{
			if (ev.TagName.Equals("revisionSyncProgress", StringComparison.Ordinal))
			{
				return new LoreProgress
				{
					Files = ev.GetInt64("fileUpdate"),
					TotalFiles = ev.GetInt64("fileUpdateTotal"),
					Deletes = ev.GetInt64("fileDelete"),
					TotalDeletes = ev.GetInt64("fileDeleteTotal"),
					Automerges = ev.GetInt64("fileAutomerge"),
					Conflicts = ev.GetInt64("fileConflict"),
					Bytes = ev.GetInt64("bytesUpdate"),
					TotalBytes = ev.GetInt64("bytesUpdateTotal"),
					DiscoveryComplete = ev.GetBoolean("discoveryComplete"),
				};
			}
			if ((ev.TagName.Equals("repositoryCloneProgress", StringComparison.Ordinal) || ev.TagName.Equals("repositoryCloneEnd", StringComparison.Ordinal)) && ev.Data.ValueKind == JsonValueKind.Object && ev.Data.TryGetProperty("count", out JsonElement count))
			{
				return new LoreProgress
				{
					Files = LoreEvent.GetInt64(count, "fileComplete"),
					TotalFiles = LoreEvent.GetInt64(count, "fileCount"),
					Bytes = LoreEvent.GetInt64(count, "bytesTransferred"),
					TotalBytes = LoreEvent.GetInt64(count, "bytesTotal"),
					DiscoveryComplete = LoreEvent.GetBoolean(count, "discoveryComplete"),
				};
			}
			return null;
		}

		/// <inheritdoc/>
		public override string ToString() => $"{Files}/{TotalFiles} files, {Deletes}/{TotalDeletes} deletes, {Bytes}/{TotalBytes} bytes{(DiscoveryComplete ? "" : " (discovering)")}";
	}

	/// <summary>
	/// State of an instance, from <c>lore status --revision-only</c> (repositoryStatusRevision event)
	/// </summary>
	public sealed class LoreInstanceState
	{
		/// <summary>
		/// Repository id
		/// </summary>
		public string Repository { get; init; } = String.Empty;

		/// <summary>
		/// Current branch id
		/// </summary>
		public string BranchId { get; init; } = String.Empty;

		/// <summary>
		/// Current branch name
		/// </summary>
		public string BranchName { get; init; } = String.Empty;

		/// <summary>
		/// Signature of the revision the instance is synced to
		/// </summary>
		public string Revision { get; init; } = String.Empty;

		/// <summary>
		/// Number of that revision on its branch
		/// </summary>
		public long RevisionNumber { get; init; }

		/// <summary>
		/// Creates the state from a repositoryStatusRevision event
		/// </summary>
		public static LoreInstanceState FromEvent(LoreEvent ev) => new LoreInstanceState
		{
			Repository = ev.GetString("repository") ?? String.Empty,
			BranchId = ev.GetString("branch") ?? String.Empty,
			BranchName = ev.GetString("branchName") ?? String.Empty,
			Revision = ev.GetString("revision") ?? String.Empty,
			RevisionNumber = ev.GetInt64("revisionNumber"),
		};
	}
}
