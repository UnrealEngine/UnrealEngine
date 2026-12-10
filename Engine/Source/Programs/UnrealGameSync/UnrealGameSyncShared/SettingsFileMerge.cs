// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.Json.Serialization;
using EpicGames.Core;
using JsonObject = System.Text.Json.Nodes.JsonObject;

namespace UnrealGameSync
{
	/// <summary>
	/// A settings object and its file as this process last read or wrote them (see <see cref="SettingsFileMerge"/>)
	/// </summary>
	public sealed class SettingsFileBaseline
	{
		/// <summary>
		/// The object's JSON then, or null if it hasn't been read from or written to the file
		/// </summary>
		internal byte[]? Json { get; set; }

		/// <summary>
		/// The file's content then, or null if there was none
		/// </summary>
		internal byte[]? FileData { get; set; }
	}

	/// <summary>
	/// Keeps a settings file that several processes use (the GUI, the command line tool, another UGS) from losing changes. A process holds
	/// the settings in memory, and another one may save the file meanwhile (eg. 'ugs backend' while the GUI has the workspace open): a save
	/// merges with what's in the file, so only the properties this process changed overwrite it, and a reload picks up the other process's
	/// changes. Properties this build doesn't know are kept too.
	/// </summary>
	public static class SettingsFileMerge
	{
		static readonly JsonNodeOptions s_nodeOptions = new JsonNodeOptions { PropertyNameCaseInsensitive = true };
		static readonly JsonDocumentOptions s_documentOptions = new JsonDocumentOptions { AllowTrailingCommas = true, CommentHandling = JsonCommentHandling.Skip };
		static readonly JsonSerializerOptions s_writeOptions = new JsonSerializerOptions { WriteIndented = true };

		/// <summary>
		/// Records the object as just read from or written to the file
		/// </summary>
		/// <param name="baseline">Record to update</param>
		/// <param name="file">The settings file</param>
		/// <param name="value">The settings object</param>
		/// <param name="fileData">The file's content, if known (else it's read)</param>
		public static void Record<T>(SettingsFileBaseline baseline, FileReference file, T value, byte[]? fileData = null) where T : class
		{
			baseline.Json = Utility.SerializeJson(value);
			baseline.FileData = fileData ?? TryReadFile(file);
		}

		/// <summary>
		/// Whether another process wrote the file since this one last read or wrote it
		/// </summary>
		public static bool ChangedOnDisk(SettingsFileBaseline baseline, FileReference file)
		{
			if (baseline.Json == null)
			{
				return false;
			}
			byte[]? fileData = TryReadFile(file);
			return fileData != null && (baseline.FileData == null || !fileData.AsSpan().SequenceEqual(baseline.FileData));
		}

		/// <summary>
		/// Writes the object to the file, merged with what's there (see <see cref="Merge{T}(FileReference, T, SettingsFileBaseline, IReadOnlyCollection{string})"/>); the merged settings are copied into the object
		/// </summary>
		/// <param name="file">The settings file</param>
		/// <param name="value">The settings object</param>
		/// <param name="baseline">The object and file as this process last read or wrote them (updated)</param>
		/// <param name="own">Properties (JSON names) whose value always comes from the object, eg. the workspace and project a GUI tab is for</param>
		public static void Save<T>(FileReference file, T value, SettingsFileBaseline baseline, IReadOnlyCollection<string> own) where T : class
		{
			byte[]? data = null;
			byte[]? fileData = (baseline.Json != null) ? TryReadFile(file) : null;
			JsonObject? merged = (fileData != null) ? Merge(fileData, value, baseline, own) : null;
			if (merged != null)
			{
				data = Encoding.UTF8.GetBytes(merged.ToJsonString(s_writeOptions));
				T? mergedValue = TryDeserialize<T>(data);
				if (mergedValue == null)
				{
					data = null;
				}
				else
				{
					CopyJsonProperties(mergedValue, value, own);
				}
			}
			data ??= Utility.SerializeJson(value);
			FileReference.WriteAllBytes(file, data);
			Record(baseline, file, value, data);
		}

		/// <summary>
		/// Picks up the changes another process saved to the file since this one last read or wrote it. What this process changed since (and
		/// the properties in <paramref name="own"/>) stays as it is. Returns whether the object changed.
		/// </summary>
		public static bool Reload<T>(FileReference file, T value, SettingsFileBaseline baseline, IReadOnlyCollection<string> own) where T : class
		{
			if (!ChangedOnDisk(baseline, file))
			{
				return false;
			}

			// A file being written can't be read yet: the next change event tries again
			byte[]? fileData = TryReadFile(file);
			T? onDisk = (fileData != null) ? TryDeserialize<T>(fileData) : null;
			JsonObject? merged = (onDisk != null) ? Merge(fileData!, value, baseline, own) : null;
			T? mergedValue = (merged != null) ? TryDeserialize<T>(Encoding.UTF8.GetBytes(merged.ToJsonString())) : null;
			if (onDisk == null || mergedValue == null)
			{
				return false;
			}

			byte[] before = Utility.SerializeJson(value);
			CopyJsonProperties(mergedValue, value, own);

			// From here, the file is what this process last read: what it changed and hasn't saved shows as changed at the next save
			baseline.Json = Utility.SerializeJson(onDisk);
			baseline.FileData = fileData;
			return !before.AsSpan().SequenceEqual(Utility.SerializeJson(value));
		}

		/// <summary>
		/// The object merged with the file: each top-level property this process changed since its baseline (and each property in
		/// <paramref name="own"/>) has the object's value; the others, and the properties this build doesn't know, have the file's. Null if
		/// the file can't be read.
		/// </summary>
		public static JsonObject? Merge<T>(FileReference file, T value, SettingsFileBaseline baseline, IReadOnlyCollection<string> own) where T : class
		{
			byte[]? fileData = TryReadFile(file);
			return (fileData != null) ? Merge(fileData, value, baseline, own) : null;
		}

		static JsonObject? Merge<T>(byte[] fileData, T value, SettingsFileBaseline baseline, IReadOnlyCollection<string> own) where T : class
		{
			JsonObject? theirs = TryParse(fileData);
			JsonObject? mine = TryParse(Utility.SerializeJson(value));
			if (theirs == null || mine == null)
			{
				return null;
			}
			JsonObject? original = (baseline.Json != null) ? TryParse(baseline.Json) : null;

			JsonObject merged = new JsonObject(s_nodeOptions);
			foreach (string name in mine.Select(x => x.Key).Concat(theirs.Select(x => x.Key)).Distinct(StringComparer.OrdinalIgnoreCase))
			{
				JsonNode? mineValue = mine[name];
				bool changedHere = (original != null) ? !JsonNode.DeepEquals(original[name], mineValue) : (mineValue != null);
				JsonNode? pick = (changedHere || own.Contains(name, StringComparer.OrdinalIgnoreCase)) ? mineValue : theirs[name];
				if (pick != null)
				{
					merged[name] = pick.DeepClone();
				}
			}
			return merged;
		}

		/// <summary>
		/// Copies the JSON properties of one settings object onto another (public, settable and not [JsonIgnore]), except those named
		/// </summary>
		public static void CopyJsonProperties<T>(T source, T target, IReadOnlyCollection<string> except) where T : class
		{
			foreach (PropertyInfo property in typeof(T).GetProperties(BindingFlags.Public | BindingFlags.Instance))
			{
				string jsonName = property.GetCustomAttribute<JsonPropertyNameAttribute>()?.Name ?? property.Name;
				if (property.CanRead && property.SetMethod != null && property.SetMethod.IsPublic && property.GetIndexParameters().Length == 0 && property.GetCustomAttribute<JsonIgnoreAttribute>() == null && !except.Contains(jsonName, StringComparer.OrdinalIgnoreCase))
				{
					property.SetValue(target, property.GetValue(source));
				}
			}
		}

		static byte[]? TryReadFile(FileReference file)
		{
			try
			{
				byte[] data = FileReference.ReadAllBytes(file);
				return (data.Length >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) ? data[3..] : data;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				return null;
			}
		}

		static JsonObject? TryParse(byte[] data)
		{
			try
			{
				return JsonNode.Parse(data, s_nodeOptions, s_documentOptions) as JsonObject;
			}
			catch (JsonException)
			{
				return null;
			}
		}

		static T? TryDeserialize<T>(byte[] data) where T : class
		{
			try
			{
				return JsonSerializer.Deserialize<T>(data, Utility.DefaultJsonSerializerOptions);
			}
			catch (JsonException)
			{
				return null;
			}
		}
	}
}
