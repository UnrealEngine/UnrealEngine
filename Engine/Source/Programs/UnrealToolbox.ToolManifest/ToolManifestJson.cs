// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using System.Text.Json.Serialization;
using System.Text.Json.Serialization.Metadata;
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
		/// Strict deserializer settings used for manifest authoring.
		/// </summary>
		public static JsonSerializerOptions DeserializerOptions { get; } = CreateDeserializerOptions();

		/// <summary>
		/// Runtime settings that ignore unknown Tool Extension metadata while retaining strict
		/// validation of the manifest root, executable commands, and known extension fields.
		/// </summary>
		public static JsonSerializerOptions RuntimeDeserializerOptions { get; } = CreateRuntimeDeserializerOptions();

		/// <summary>
		/// Loads a Toolbox.json file. If the manifest is absent, recovers a pending transaction.
		/// </summary>
		public static ToolConfig Load(FileReference file)
		{
			DirectoryReference packageDir = file.Directory ?? throw new InvalidDataException($"Tool manifest file has no package directory: {file.FullName}");
			if (FileReference.Exists(file))
			{
				ToolConfig manifestConfig = JsonSerializer.Deserialize<ToolConfig>(FileReference.ReadAllBytes(file), DeserializerOptions) ?? new ToolConfig();
				MsiInstallerManifest.LoadIfPresent(file, packageDir);
				return manifestConfig;
			}

			FileReference incomingFile = GetIncomingFile(file);
			if (!FileReference.Exists(incomingFile))
			{
				throw new FileNotFoundException($"Tool manifest does not exist: {file.FullName}", file.FullName);
			}

			ToolConfig config;
			try
			{
				config = JsonSerializer.Deserialize<ToolConfig>(FileReference.ReadAllBytes(incomingFile), DeserializerOptions) ?? new ToolConfig();
				MsiInstallerManifest.LoadIfPresent(incomingFile, packageDir);
			}
			catch (Exception exception) when (exception is JsonException || exception is InvalidDataException { InnerException: JsonException })
			{
				throw new IOException($"Unable to recover pending tool manifest transaction: {incomingFile.FullName}", exception);
			}

			try
			{
				FileReference.Move(incomingFile, file, false);
			}
			catch (Exception exception) when (exception is IOException || exception is UnauthorizedAccessException)
			{
				throw new IOException($"Unable to recover pending tool manifest transaction: {incomingFile.FullName}", exception);
			}
			return config;
		}

		/// <summary>
		/// Loads a versioned tool-owned descriptor, recovering a validated pending transaction if the file is absent.
		/// </summary>
		public static ToolOwnedToolDescriptor LoadToolOwnedDescriptor(FileReference file)
		{
			if (FileReference.Exists(file))
			{
				return JsonSerializer.Deserialize<ToolOwnedToolDescriptor>(FileReference.ReadAllBytes(file), DeserializerOptions)
					?? throw new InvalidDataException("A tool-owned descriptor must contain a JSON object.");
			}

			FileReference incomingFile = GetIncomingFile(file);
			if (!FileReference.Exists(incomingFile))
			{
				throw new FileNotFoundException($"Tool-owned descriptor does not exist: {file.FullName}", file.FullName);
			}

			ToolOwnedToolDescriptor descriptor;
			try
			{
				descriptor = JsonSerializer.Deserialize<ToolOwnedToolDescriptor>(FileReference.ReadAllBytes(incomingFile), DeserializerOptions)
					?? throw new InvalidDataException("A tool-owned descriptor must contain a JSON object.");
				ToolManifestValidationIssue? error = ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor).Issues
					.FirstOrDefault(issue => issue.Severity == ToolManifestValidationSeverity.Error);
				if (error != null)
				{
					throw new InvalidDataException($"Tool-owned descriptor is invalid: {error.Path}: {error.Message}");
				}
			}
			catch (Exception exception) when (exception is JsonException || exception is InvalidDataException)
			{
				throw new IOException($"Unable to recover pending tool-owned descriptor transaction: {incomingFile.FullName}", exception);
			}

			try
			{
				FileReference.Move(incomingFile, file, false);
			}
			catch (Exception exception) when (exception is IOException || exception is UnauthorizedAccessException)
			{
				throw new IOException($"Unable to recover pending tool-owned descriptor transaction: {incomingFile.FullName}", exception);
			}
			return descriptor;
		}

		/// <summary>
		/// Saves a versioned tool-owned descriptor with atomic file replacement.
		/// </summary>
		public static void SaveToolOwnedDescriptor(FileReference file, ToolOwnedToolDescriptor descriptor)
			=> SaveObject(file, descriptor);

		/// <summary>
		/// Saves a Toolbox.json file.
		/// </summary>
		public static void Save(FileReference file, ToolConfig config)
			=> SaveObject(file, config);

		static void SaveObject<T>(FileReference file, T config)
		{
			if (file.Directory != null)
			{
				DirectoryReference.CreateDirectory(file.Directory);
			}
			byte[] data = JsonSerializer.SerializeToUtf8Bytes(config, SerializerOptions);
			FileAttributes? originalAttributes = MakeWritableIfExists(file);
			bool completed = false;
			try
			{
				using (FileTransactionStream stream = FileTransaction.OpenWrite(file))
				{
					stream.Write(data);
					stream.CompleteTransaction();
					completed = true;
				}
			}
			catch
			{
				if (!completed && originalAttributes != null && FileReference.Exists(file))
				{
					File.SetAttributes(file.FullName, originalAttributes.Value);
				}
				throw;
			}
		}

		/// <summary>
		/// Returns the manifest file for a package directory.
		/// </summary>
		public static FileReference GetManifestFile(DirectoryReference packageDir)
			=> FileReference.Combine(packageDir, "Toolbox.json");

		/// <summary>
		/// Loads a Toolbox.json file, recovering a pending transaction when the manifest is absent,
		/// or returns an empty config only when neither exists.
		/// </summary>
		public static ToolConfig LoadOrCreate(DirectoryReference packageDir)
		{
			FileReference file = GetManifestFile(packageDir);
			FileReference incomingFile = GetIncomingFile(file);
			if (!FileReference.Exists(file) && !FileReference.Exists(incomingFile))
			{
				return new ToolConfig();
			}
			return Load(file);
		}

		static FileReference GetIncomingFile(FileReference file)
			=> FileReference.Combine(file.Directory, file.GetFileName() + ".incoming");

		static FileAttributes? MakeWritableIfExists(FileReference file)
		{
			if (!FileReference.Exists(file))
			{
				return null;
			}

			FileAttributes attributes = File.GetAttributes(file.FullName);
			if (!attributes.HasFlag(FileAttributes.ReadOnly))
			{
				return null;
			}

			File.SetAttributes(file.FullName, attributes & ~FileAttributes.ReadOnly);
			return attributes;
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

		static JsonSerializerOptions CreateRuntimeDeserializerOptions()
		{
			DefaultJsonTypeInfoResolver resolver = new DefaultJsonTypeInfoResolver();
			resolver.Modifiers.Add((JsonTypeInfo typeInfo) =>
			{
				if (typeInfo.Type == typeof(ToolExtensionConfig))
				{
					typeInfo.UnmappedMemberHandling = JsonUnmappedMemberHandling.Skip;
				}
			});
			JsonSerializerOptions options = CreateDeserializerOptions();
			options.TypeInfoResolver = resolver;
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
