// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace EpicGames.Horde.Issues.Handlers
{
	/// <summary>
	/// Instance of an issue handler for localization warnings/errors
	/// </summary>
	[IssueHandler]
	public class LocalizationIssueHandler : IssueHandler
	{
		private class LocalizationData
		{
			public string File = "";
			public bool FileFromObjectPath = false; // True when _file was derived from an Unreal asset object path (so the on-disk extension - .uasset vs .umap - is ambiguous).
			public int Line = -1;
			public string Location = ""; // This can be {pathToFile}({line}), just {pathToFile} or multiple other possibilities including {notAFile}. Let's never assume it is easy to parse.
			public string LocalizationNamespace = "";
			public string LocalizationKey = "";

			public string ConflictFile = "";
			public bool ConflictFileFromObjectPath = false; // See _fileFromObjectPath.
			public int ConflictLine = -1;
			public string ConflictLocation = ""; // This can be {pathToFile}({line}), just {pathToFile} or multiple other possibilities including {notAFile}. Let's never assume it is easy to parse.
			public string ConflictLocalizationNamespace = "";
			public string ConflictLocalizationKey = "";

			public bool HasLocalizationKey() { return !System.String.IsNullOrEmpty(LocalizationKey); }
			public string GetNamespaceKeyString() { return HasLocalizationKey() ? LocalizationNamespace + "," + LocalizationKey : ""; }

			public bool HasFile() { return !System.String.IsNullOrEmpty(File); }
			public bool HasConflictFile() { return !System.String.IsNullOrEmpty(ConflictFile); }
			public bool HasAnyFile() { return HasFile() || HasConflictFile(); }
		}

		readonly IssueHandlerContext _context;
		readonly IssueEventGroup _issuesWithoutClearSuspects;
		readonly List<IssueEventGroup> _issues = [];

		/// <inheritdoc/>
		public override int Priority => 10;

		/// <summary>
		/// Constructor
		/// </summary>
		public LocalizationIssueHandler(IssueHandlerContext context)
		{
			_context = context;
			_issuesWithoutClearSuspects = CreateNewIssueGroup();
		}

		/// <summary>
		/// Determines if the given event id matches
		/// </summary>
		/// <param name="eventId">The event id to compare</param>
		/// <returns>True if the given event id matches</returns>
		public static bool IsMatchingEventId(EventId? eventId)
		{
			return eventId == KnownLogEvents.Engine_Localization;
		}

		/// <summary>
		/// Determines if an event should be masked by this 
		/// </summary>
		/// <param name="eventId"></param>
		/// <returns></returns>
		static bool IsMaskedEventId(EventId eventId)
		{
			return eventId == KnownLogEvents.ExitCode;
		}

		private IssueEventGroup CreateNewIssueGroup()
		{
			string localizationIssueGroup = "Localization";
			string localizationSummaryTemplate = System.String.Format("{0}Localization {{Severity}}{1}",
				System.String.IsNullOrEmpty(_context.NodeName) ? "" : "{Meta:Node}: ",
				System.String.IsNullOrEmpty(_context.StreamId.ToString()) ? "" : " in {Meta:Stream}");

			IssueEventGroup newIssueGroup = new(localizationIssueGroup, localizationSummaryTemplate, IssueChangeFilter.All);

			if (!System.String.IsNullOrEmpty(_context.NodeName))
			{
				newIssueGroup.Metadata.Add("Node", _context.NodeName);
			}
			if (!System.String.IsNullOrEmpty(_context.StreamId.ToString()))
			{
				newIssueGroup.Metadata.Add("Stream", _context.StreamId.ToString());
			}

			return newIssueGroup;
		}

		/// <summary>
		/// Generate all the IssueKeys with the extracted LocalizationData
		/// </summary>
		/// <param name="keys">Set of keys</param>
		/// <param name="data">The localization data</param>
		private static void AddLocalizationIssueKeys(HashSet<IssueKey> keys, LocalizationData data)
		{
			if (data.HasFile())
			{
				AddFileKeys(keys, data.File, data.FileFromObjectPath);
			}

			if (data.HasConflictFile())
			{
				AddFileKeys(keys, data.ConflictFile, data.ConflictFileFromObjectPath);
			}

			if (data.HasLocalizationKey())
			{
				keys.Add(new IssueKey(data.GetNamespaceKeyString(), IssueKeyType.None));
			}
		}

		/// <summary>
		/// Adds the File issue key(s) for a single localization file. 
		/// 
		/// Edgecase covered: An Unreal asset object path only tells us the package name, not whether the on-disk asset 
		/// is a .uasset or a .umap (a level can also host localized text), so for those we add both candidates. 
		/// Horde matches a suspect changelist file by basename including extension, so the candidate that does 
		/// not exist simply never matches anything.
		/// </summary>
		/// <param name="keys">Set of keys</param>
		/// <param name="file">The resolved on-disk filename (with extension)</param>
		/// <param name="fromAssetObjectPath">True if <paramref name="file"/> was derived from an asset object path</param>
		private static void AddFileKeys(HashSet<IssueKey> keys, string file, bool fromAssetObjectPath)
		{
			keys.AddSourceFile(file, IssueKeyType.File);

			const string UAssetExtension = ".uasset";
			const string UMapExtension = ".umap";
			if (fromAssetObjectPath && file.EndsWith(UAssetExtension, System.StringComparison.OrdinalIgnoreCase))
			{
				keys.AddSourceFile(String.Concat(file.AsSpan(0, file.Length - UAssetExtension.Length), UMapExtension), IssueKeyType.File);
			}
		}

		/// <summary>
		/// Extracts the localization data from the properties of an IssueEvent
		/// </summary>
		/// <param name="issueEvent">The event data</param>
		private static LocalizationData GetLocalizationData(IssueEvent issueEvent)
		{
			LocalizationData data = new();

			foreach (JsonLogEvent line in issueEvent.Lines)
			{
				JsonDocument document = JsonDocument.Parse(line.Data);

				JsonElement properties;
				if (document.RootElement.TryGetProperty("properties", out properties) && properties.ValueKind == JsonValueKind.Object)
				{
					foreach (JsonProperty property in properties.EnumerateObject())
					{
						if (property.NameEquals("file") && property.Value.ValueKind == JsonValueKind.String)
						{
							data.File = property.Value.GetString()!;
						}
						else if (property.NameEquals("line") && property.Value.ValueKind == JsonValueKind.Number)
						{
							data.Line = property.Value.GetInt32();
						}
						else if (property.NameEquals("location") && property.Value.ValueKind == JsonValueKind.String)
						{
							data.Location = property.Value.GetString()!;
						}
						else if (property.NameEquals("locNamespace") && property.Value.ValueKind == JsonValueKind.String)
						{
							data.LocalizationNamespace = property.Value.GetString()!;
						}
						// "locID" is deprecated and will be removed soon
						else if ((property.NameEquals("locKey") || property.NameEquals("locID")) && property.Value.ValueKind == JsonValueKind.String)
						{
							data.LocalizationKey = property.Value.GetString()!;
						}
						else if (property.NameEquals("conflictFile") && property.Value.ValueKind == JsonValueKind.String)
						{
							data.ConflictFile = property.Value.GetString()!;
						}
						else if (property.NameEquals("conflictLine") && property.Value.ValueKind == JsonValueKind.Number)
						{
							data.ConflictLine = property.Value.GetInt32();
						}
						else if (property.NameEquals("conflictLocation") && property.Value.ValueKind == JsonValueKind.String)
						{
							data.ConflictLocation = property.Value.GetString()!;
						}
						else if (property.NameEquals("conflictLocNamespace") && property.Value.ValueKind == JsonValueKind.String)
						{
							data.ConflictLocalizationNamespace = property.Value.GetString()!;
						}
						else if (property.NameEquals("conflictLocKey") && property.Value.ValueKind == JsonValueKind.String)
						{
							data.ConflictLocalizationKey = property.Value.GetString()!;
						}
					}
				}
			}

			// The 'file'/'conflictFile' properties are already concrete on-disk filenames (with their
			// extension) emitted by the localization commandlets, so we keep them verbatim. Only fall back
			// to parsing 'location'/'conflictLocation' when no explicit file was provided.
			if (System.String.IsNullOrEmpty(data.File))
			{
				data.File = ConvertLocationToFileName(data.Location, out data.FileFromObjectPath);
			}
			if (System.String.IsNullOrEmpty(data.ConflictFile))
			{
				data.ConflictFile = ConvertLocationToFileName(data.ConflictLocation, out data.ConflictFileFromObjectPath);
			}

			return data;
		}

		/// <summary>
		/// Set of file extensions that identify a 'location' as a concrete source/loc file path rather than
		/// an Unreal asset object path. Matched against the basename's final extension (case-insensitive).
		/// </summary>
		private static readonly HashSet<string> s_fileExtensions = new(System.StringComparer.OrdinalIgnoreCase)
		{
			// Source
			"c", "cc", "cxx", "cpp", "inl", "m", "mm", "rc", "h", "hpp", "hxx", "usf", "ush", "ini", "cs", "verse",
			// Localization data
			"manifest", "archive", "po", "locres", "locmeta", "csv", "json",
			// Content
			"uasset", "umap",
		};

		/// <summary>
		/// A localization 'location'/'conflictLocation' is one of:
		///   - a source/loc file path, optionally suffixed with a line number, e.g. "Plugins/Foo/Bar.cpp(50)"
		///   - an Unreal asset object path, e.g. "/Plugin/Path/Asset.Asset.SubObject.Messages(0).Message"
		/// Convert it to the concrete on-disk filename (keeping the extension) that Perforce will report for
		/// the changelist that introduced it, so Horde's suspect matching (which compares file basenames
		/// *including* their extension) can find the author. Returns an empty string if nothing usable.
		/// </summary>
		/// <param name="location">The raw location string</param>
		/// <param name="isAssetObjectPath">Set to true when the location resolved as an Unreal asset object path (so the on-disk extension is ambiguous)</param>
		private static string ConvertLocationToFileName(string location, out bool isAssetObjectPath)
		{
			isAssetObjectPath = false;

			if (System.String.IsNullOrEmpty(location))
			{
				return "";
			}

			string trimmed = location;

			// Strip a trailing "(line)" suffix only. Asset object paths embed parenthesized array indices
			// mid-string (e.g. "Messages(0).Message"), so we must not touch anything but the very end.
			if (trimmed[trimmed.Length - 1] == ')')
			{
				int openParen = trimmed.LastIndexOf('(');
				if (openParen >= 0 && openParen + 1 < trimmed.Length - 1)
				{
					bool allDigits = true;
					for (int i = openParen + 1; i < trimmed.Length - 1; ++i)
					{
						if (!System.Char.IsDigit(trimmed[i]))
						{
							allDigits = false;
							break;
						}
					}
					if (allDigits)
					{
						trimmed = trimmed.Substring(0, openParen);
					}
				}
			}

			if (trimmed.Length == 0)
			{
				return "";
			}

			// Isolate the basename so that dots in directory names don't confuse extension detection.
			int lastSeparator = trimmed.LastIndexOfAny(['/', '\\']);
			string directory = lastSeparator >= 0 ? trimmed.Substring(0, lastSeparator + 1) : "";
			string baseName = lastSeparator >= 0 ? trimmed.Substring(lastSeparator + 1) : trimmed;

			int firstDot = baseName.IndexOf('.', System.StringComparison.Ordinal);
			if (firstDot <= 0)
			{
				// No '.' to reason about - return as-is (could be an extension-less file).
				return trimmed;
			}

			int lastDot = baseName.LastIndexOf('.');
			string extension = baseName.Substring(lastDot + 1);
			if (s_fileExtensions.Contains(extension))
			{
				// Looks like a real "Name.ext" file path - keep it (with extension).
				return trimmed;
			}

			// Otherwise treat it as an Unreal asset object path "/Mount/Path/Package.Object.Sub...".
			// The on-disk asset is "<Package>.uasset" (or .umap for a level), where <Package> is the basename
			// up to the first dot. We report this so the caller can also consider the .umap candidate.
			isAssetObjectPath = true;
			string packageName = baseName.Substring(0, firstDot);
			return directory + packageName + ".uasset";
		}

		/// <inheritdoc/>
		public override bool HandleEvent(IssueEvent issueEvent)
		{
			if (issueEvent.EventId != null)
			{
				EventId eventId = issueEvent.EventId.Value;
				if (IsMatchingEventId(eventId))
				{
					LocalizationData data = GetLocalizationData(issueEvent);

					IssueEventGroup issueGroup;
					if (data.HasAnyFile())
					{
						// Create a new issue group (might be grouped later based on keys)
						issueGroup = CreateNewIssueGroup();
					}
					else
					{
						// If we have no idea on the file an issue is associated with, then we won't be able to narrow down a suspect.
						// If we can't narrow down a suspect. There is no gain to split the issues amongst different issueGroup.
						// Actually, there is only a risk of creating thousands of issue group if localization is in a weird/broken state.
						issueGroup = _issuesWithoutClearSuspects;
					}

					// Add current event to the chosen issueGroup
					issueGroup.Events.Add(issueEvent);

					AddLocalizationIssueKeys(issueGroup.Keys, data);

					if (issueGroup.Keys.Count > 0 && !_issues.Contains(issueGroup))
					{
						_issues.Add(issueGroup);
						issueEvent.AuditLogger?.LogDebug("{IssueType} issue added for event: '{Event}'", issueGroup.Type, issueEvent.Render());
					}

					return true;
				}
				else if (_issues.Count > 0 && IsMaskedEventId(eventId))
				{
					return true;
				}
			}
			return false;
		}

		/// <inheritdoc/>
		public override IEnumerable<IssueEventGroup> GetIssues() => _issues;
	}
}
