// Copyright Epic Games, Inc. All Rights Reserved.

using System.Text.Json;
using System.Text.Json.Serialization;
using EpicGames.Core;

namespace UnrealToolbox
{
	/// <summary>
	/// Shared JSON helpers for Toolbox manifests.
	/// </summary>
	public static class ToolManifestJson
	{
		/// <summary>
		/// Serializer settings used for Toolbox.json.
		/// </summary>
		public static JsonSerializerOptions SerializerOptions { get; } = CreateSerializerOptions();

		/// <summary>
		/// Deserializer settings used for Toolbox.json.
		/// </summary>
		public static JsonSerializerOptions DeserializerOptions { get; } = CreateDeserializerOptions();

		/// <summary>
		/// Loads a Toolbox.json file.
		/// </summary>
		public static ToolConfig Load(FileReference file)
		{
			byte[] data = FileReference.ReadAllBytes(file);
			return JsonSerializer.Deserialize<ToolConfig>(data, DeserializerOptions) ?? new ToolConfig();
		}

		/// <summary>
		/// Saves a Toolbox.json file.
		/// </summary>
		public static void Save(FileReference file, ToolConfig config)
		{
			if (file.Directory != null)
			{
				DirectoryReference.CreateDirectory(file.Directory);
			}
			byte[] data = JsonSerializer.SerializeToUtf8Bytes(config, SerializerOptions);
			FileReference.WriteAllBytes(file, data);
		}

		/// <summary>
		/// Returns the manifest file for a package directory.
		/// </summary>
		public static FileReference GetManifestFile(DirectoryReference packageDir)
			=> FileReference.Combine(packageDir, "Toolbox.json");

		/// <summary>
		/// Loads a Toolbox.json file if it exists, otherwise returns an empty config.
		/// </summary>
		public static ToolConfig LoadOrCreate(DirectoryReference packageDir)
		{
			FileReference file = GetManifestFile(packageDir);
			return FileReference.Exists(file) ? Load(file) : new ToolConfig();
		}

		static JsonSerializerOptions CreateSerializerOptions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions
			{
				DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
				PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
				WriteIndented = true,
			};
			return options;
		}

		static JsonSerializerOptions CreateDeserializerOptions()
		{
			JsonSerializerOptions options = new JsonSerializerOptions
			{
				AllowTrailingCommas = true,
				PropertyNameCaseInsensitive = true,
				ReadCommentHandling = JsonCommentHandling.Skip,
				UnmappedMemberHandling = JsonUnmappedMemberHandling.Disallow,
			};
			return options;
		}
	}
}
