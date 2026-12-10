// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Text.Json;
using AutomationTool;
using Microsoft.Extensions.Logging;
using static AutomationTool.CommandUtils;

namespace EpicGames.Localization
{
	/// <summary>
	/// Reads the localization info file (&lt;Target&gt;.locinfo) that sits next to a manifest and records, for each
	/// localization step, the revision control revision it last succeeded at and the one it last changed its outputs at.
	///
	/// Read-only on purpose. The file is written by the localization commandlets (UE::Localization::LocInfo), and a
	/// second writer formatting its JSON even slightly differently would rewrite the file on every alternating run.
	/// </summary>
	public static class LocInfoFile
	{
		/// <summary>Steps recorded in the file, named as they appear in its Steps object.</summary>
		public static class StepNames
		{
			public const string Gather = "Gather";
			public const string Download = "Download";
			public const string Import = "Import";
			public const string Export = "Export";
			public const string Compile = "Compile";
			public const string Upload = "Upload";
		}

		/// <summary>The revisions recorded for each step, named as they appear in the step's entry.</summary>
		public static class RevisionNames
		{
			/// <summary>The last revision the step completed at with no failure, whether or not it changed anything.</summary>
			public const string LastSucceeded = "LastSucceeded";

			/// <summary>The last revision the step changed its outputs at, even if it then failed.</summary>
			public const string LastChanged = "LastChanged";
		}

		/// <summary>The only format version read. Version 1, which recorded a single gather revision, isn't.</summary>
		private const int FormatVersion = 2;

		/// <summary>Path of the localization info file that goes next to this project's manifest.</summary>
		public static string GetLocInfoPath(string RootWorkingDirectory, ProjectImportExportInfo ProjectImportExportInfo)
		{
			string ManifestDirectory = CommandUtils.CombinePaths(RootWorkingDirectory, ProjectImportExportInfo.DestinationPath);
			return Path.GetFullPath(Path.Combine(ManifestDirectory, Path.GetFileNameWithoutExtension(ProjectImportExportInfo.ManifestName) + ".locinfo"));
		}

		/// <summary>
		/// One of the revisions recorded for the given step (see <see cref="RevisionNames"/>), or null when that is
		/// undefined - the file is missing, unreadable, from another format version, or doesn't record it.
		/// </summary>
		public static string ReadStepRevision(string LocInfoPath, string StepName, string RevisionName)
		{
			if (!File.Exists(LocInfoPath))
			{
				return null;
			}

			try
			{
				using JsonDocument LocInfoDocument = JsonDocument.Parse(File.ReadAllText(LocInfoPath));
				JsonElement Root = LocInfoDocument.RootElement;
				if (Root.ValueKind != JsonValueKind.Object
					|| !Root.TryGetProperty("FormatVersion", out JsonElement FormatVersionElement)
					|| !FormatVersionElement.TryGetInt32(out int FileFormatVersion)
					// Any other version records nothing: an older one isn't read, and a newer one may mean something we can't know
					|| FileFormatVersion != FormatVersion)
				{
					return null;
				}

				return Root.TryGetProperty("Steps", out JsonElement Steps)
					&& Steps.TryGetProperty(StepName, out JsonElement Step)
					&& Step.TryGetProperty(RevisionName, out JsonElement Revision)
						? NullIfEmpty(Revision.GetString())
						: null;
			}
			// InvalidOperationException is how JsonElement reports a value of the wrong kind, such as "Steps": null
			catch (Exception Ex) when (Ex is JsonException || Ex is InvalidOperationException || Ex is IOException || Ex is UnauthorizedAccessException)
			{
				Logger.LogWarning("Could not read the localization info file '{Path}' ({Message}). Treating every step's revision as undefined.", LocInfoPath, Ex.Message);
				return null;
			}
		}

		private static string NullIfEmpty(string Value) => String.IsNullOrWhiteSpace(Value) ? null : Value;
	}

	/// <summary>
	/// Resolves an opaque revision recorded in a localization info file to the time it was submitted.
	///
	/// The file deliberately records only the revision, so reading a time out of one is the revision control
	/// system's job rather than the file's.
	/// </summary>
	public static class PerforceRevisionTime
	{
		/// <summary>The submit time of the given changelist in UTC, or null if it could not be established.</summary>
		public static DateTime? TryGetUtc(P4Connection Connection, string Revision)
		{
			if (String.IsNullOrWhiteSpace(Revision))
			{
				return null;
			}

			try
			{
				string Output;
				Connection.LogP4Output(out Output, "-z tag -F \"%time%\"", String.Format("describe -s {0}", Revision), AllowSpew: false);

				foreach (string Line in Output.Split('\n'))
				{
					if (long.TryParse(Line.Trim(), out long SecondsSinceEpoch))
					{
						return DateTimeOffset.FromUnixTimeSeconds(SecondsSinceEpoch).UtcDateTime;
					}
				}
			}
			catch (Exception Ex)
			{
				Logger.LogWarning("Could not read the submit time of revision {Revision} ({Message}).", Revision, Ex.Message);
			}

			return null;
		}
	}
}
