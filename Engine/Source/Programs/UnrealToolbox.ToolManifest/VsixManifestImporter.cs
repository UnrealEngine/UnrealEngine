// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO.Compression;
using System.Text.Json;
using EpicGames.Core;

namespace UnrealToolbox
{
	/// <summary>
	/// Imports VS Code VSIX packages into Toolbox manifest package folders.
	/// </summary>
	public static class VsixManifestImporter
	{
		const long MaxIconUncompressedSize = 8 * 1024 * 1024;
		const long MaxMetadataUncompressedSize = 1024 * 1024;

		/// <summary>
		/// Imports a VSIX into a package folder and updates Toolbox.json.
		/// </summary>
		public static VsixExtensionMetadata Import(FileReference vsixFile, DirectoryReference outputDir)
		{
			if (!FileReference.Exists(vsixFile))
			{
				throw new FileNotFoundException($"VSIX file does not exist: {vsixFile.FullName}", vsixFile.FullName);
			}

			DirectoryReference.CreateDirectory(outputDir);
			ToolConfig config = ToolManifestJson.LoadOrCreate(outputDir);
			config.ToolExtensions ??= new List<ToolExtensionConfig>();
			ValidateManifest(config, outputDir);

			VsixExtensionMetadata metadata = ReadMetadata(vsixFile);

			FileReference copiedVsix = FileReference.Combine(outputDir, vsixFile.GetFileName());
			FileReference manifestFile = ToolManifestJson.GetManifestFile(outputDir);
			ToolExtensionConfig? extension = FindExtension(config.ToolExtensions, metadata.ExtensionId);
			ValidateVsixDestination(config.ToolExtensions, config.Icon, extension, vsixFile, copiedVsix, manifestFile, outputDir);

			string? icon = String.IsNullOrWhiteSpace(metadata.Icon) ? null : metadata.Icon;
			string? iconPath = null;
			FileReference? iconFile = null;
			if (icon != null)
			{
				iconPath = NormalizeIconPath(icon);
				iconFile = FileReference.Combine(outputDir, iconPath);
				ValidateIconDestination(config.ToolExtensions, config.Icon, extension, iconFile, manifestFile, copiedVsix, outputDir, icon);
			}
			FileReference? replacedVsix = GetReplacedArtifactFile(config.ToolExtensions, config.Icon, extension, extension?.SourcePath, copiedVsix, manifestFile, copiedVsix, outputDir, isIcon: false);
			FileReference? replacedIcon = GetReplacedArtifactFile(config.ToolExtensions, config.Icon, extension, extension?.Icon, iconFile, manifestFile, copiedVsix, outputDir, isIcon: true);
			if (replacedVsix != null && iconFile != null && IsSamePath(replacedVsix, iconFile))
			{
				throw new InvalidDataException($"VSIX icon path conflicts with the existing VSIX package: {iconPath}");
			}

			DirectoryReference stagingDir = CreateStagingDirectory(outputDir);
			bool deleteStagingDir = true;
			try
			{
				FileReference stagedVsix = FileReference.Combine(stagingDir, copiedVsix.GetFileName());
				FileReference.Copy(vsixFile, stagedVsix, false);
				MakeWritableIfExists(stagedVsix);

				FileReference? stagedIcon = null;
				if (iconPath != null && icon != null)
				{
					using ZipArchive archive = ZipFile.OpenRead(stagedVsix.FullName);
					ExtractIcon(archive, icon, stagingDir);
					stagedIcon = FileReference.Combine(stagingDir, iconPath);
				}

				extension ??= AddExtension(config);

				extension.Host = "vscode";
				extension.Kind = "vsix";
				extension.Id = metadata.ExtensionId;
				extension.DisplayName = metadata.DisplayName;
				extension.Description = metadata.Description;
				extension.Icon = iconPath;
				extension.Policy = "recommended";
				extension.Management = "install";
				extension.Version = metadata.Version;
				extension.SourcePath = copiedVsix.GetFileName();
				ValidateManifest(config, packageDir: null);
				FileReference stagedManifest = ToolManifestJson.GetManifestFile(stagingDir);
				ToolManifestJson.Save(stagedManifest, config);

				List<StagedFile> stagedFiles = new List<StagedFile>();
				if (replacedVsix != null)
				{
					stagedFiles.Add(StagedFile.Remove(replacedVsix));
				}
				if (replacedIcon != null && (replacedVsix == null || !IsSamePath(replacedIcon, replacedVsix)))
				{
					stagedFiles.Add(StagedFile.Remove(replacedIcon));
				}
				stagedFiles.Add(new StagedFile(stagedVsix, copiedVsix));
				if (stagedIcon != null && iconFile != null)
				{
					stagedFiles.Add(new StagedFile(stagedIcon, iconFile));
				}
				stagedFiles.Add(new StagedFile(stagedManifest, manifestFile));
				CommitStagedFiles(stagedFiles, stagingDir, ref deleteStagingDir);
				return metadata;
			}
			finally
			{
				if (deleteStagingDir && DirectoryReference.Exists(stagingDir))
				{
					DirectoryReference.Delete(stagingDir, true);
				}
			}
		}

		/// <summary>
		/// Reads VSIX metadata without writing files.
		/// </summary>
		public static VsixExtensionMetadata ReadMetadata(FileReference vsixFile)
		{
			using ZipArchive archive = ZipFile.OpenRead(vsixFile.FullName);
			return ReadMetadata(archive, vsixFile.GetFileName());
		}

		static ToolExtensionConfig? FindExtension(List<ToolExtensionConfig> extensions, string extensionId)
			=> extensions.FirstOrDefault(x => x != null
				&& String.Equals(x.Host, "vscode", StringComparison.OrdinalIgnoreCase)
				&& String.Equals(x.Kind, "vsix", StringComparison.OrdinalIgnoreCase)
				&& String.Equals(x.Id, extensionId, StringComparison.OrdinalIgnoreCase));

		static void ValidateVsixDestination(List<ToolExtensionConfig> extensions, string? toolIcon, ToolExtensionConfig? extension, FileReference vsixFile, FileReference copiedVsix, FileReference manifestFile, DirectoryReference outputDir)
		{
			if (IsSamePath(copiedVsix, manifestFile))
			{
				throw new InvalidDataException($"VSIX package path conflicts with the Toolbox manifest: {copiedVsix.GetFileName()}");
			}
			if (!FileReference.Exists(copiedVsix))
			{
				return;
			}

			bool ownedByExtension = IsArtifactOwnedBy(extension, extension?.SourcePath, copiedVsix, outputDir);
			bool ownedByAnotherExtension = IsArtifactOwnedByAnotherExtension(extensions, extension, copiedVsix, outputDir);
			if (IsToolIcon(toolIcon, copiedVsix, outputDir)
				|| ownedByAnotherExtension
				|| (!ownedByExtension && !IsSamePath(vsixFile, copiedVsix)))
			{
				throw new InvalidDataException($"VSIX package path conflicts with an existing Toolbox package file: {copiedVsix.GetFileName()}");
			}
		}

		static void ValidateIconDestination(List<ToolExtensionConfig> extensions, string? toolIcon, ToolExtensionConfig? extension, FileReference iconFile, FileReference manifestFile, FileReference copiedVsix, DirectoryReference outputDir, string iconPath)
		{
			if (IsSamePath(iconFile, manifestFile) || IsSamePath(iconFile, copiedVsix))
			{
				throw new InvalidDataException($"VSIX icon path conflicts with a Toolbox package file: {iconPath}");
			}
			if (IsToolIcon(toolIcon, iconFile, outputDir))
			{
				throw new InvalidDataException($"VSIX icon path conflicts with a Toolbox package file: {iconPath}");
			}
			if (!FileReference.Exists(iconFile))
			{
				return;
			}

			bool ownedByExtension = IsArtifactOwnedBy(extension, extension?.Icon, iconFile, outputDir);
			bool ownedByAnotherExtension = IsArtifactOwnedByAnotherExtension(extensions, extension, iconFile, outputDir);
			if (!ownedByExtension || ownedByAnotherExtension)
			{
				throw new InvalidDataException($"VSIX icon path conflicts with an existing Toolbox package file: {iconPath}");
			}
		}

		static bool IsArtifactOwnedBy(ToolExtensionConfig? extension, string? artifactPath, FileReference artifactFile, DirectoryReference outputDir)
		{
			return extension != null && IsArtifactAtPath(artifactPath, artifactFile, outputDir);
		}

		static bool IsToolIcon(string? toolIcon, FileReference artifactFile, DirectoryReference outputDir)
			=> IsArtifactAtPath(toolIcon, artifactFile, outputDir);

		static bool IsArtifactAtPath(string? artifactPath, FileReference artifactFile, DirectoryReference outputDir)
		{
			if (String.IsNullOrWhiteSpace(artifactPath))
			{
				return false;
			}

			FileReference extensionArtifactFile = FileReference.Combine(outputDir, artifactPath);
			return IsSamePath(extensionArtifactFile, artifactFile);
		}

		static bool IsArtifactOwnedByAnotherExtension(IEnumerable<ToolExtensionConfig> extensions, ToolExtensionConfig? extension, FileReference artifactFile, DirectoryReference outputDir)
		{
			foreach (ToolExtensionConfig? candidate in extensions)
			{
				if (candidate == null || ReferenceEquals(candidate, extension))
				{
					continue;
				}

				if (IsArtifactOwnedBy(candidate, candidate.Icon, artifactFile, outputDir)
					|| IsArtifactOwnedBy(candidate, candidate.SourcePath, artifactFile, outputDir))
				{
					return true;
				}
			}
			return false;
		}

		static FileReference? GetReplacedArtifactFile(List<ToolExtensionConfig> extensions, string? toolIcon, ToolExtensionConfig? extension, string? artifactPath, FileReference? replacementFile, FileReference manifestFile, FileReference copiedVsix, DirectoryReference outputDir, bool isIcon)
		{
			if (extension == null || String.IsNullOrWhiteSpace(artifactPath))
			{
				return null;
			}

			FileReference artifactFile = FileReference.Combine(outputDir, artifactPath);
			if (replacementFile != null && IsSamePath(artifactFile, replacementFile))
			{
				return null;
			}
			if (IsSamePath(artifactFile, manifestFile) || IsSamePath(artifactFile, copiedVsix))
			{
				throw new InvalidDataException($"Existing VSIX {(isIcon ? "icon" : "package")} path conflicts with a Toolbox package file: {artifactPath}");
			}
			if (!FileReference.Exists(artifactFile)
				|| IsToolIcon(toolIcon, artifactFile, outputDir)
				|| IsArtifactOwnedByAnotherExtension(extensions, extension, artifactFile, outputDir))
			{
				return null;
			}
			return artifactFile;
		}

		static DirectoryReference CreateStagingDirectory(DirectoryReference outputDir)
		{
			DirectoryReference stagingDir = DirectoryReference.Combine(outputDir, $".vsix-import-{Guid.NewGuid():N}");
			DirectoryReference.CreateDirectory(stagingDir);
			return stagingDir;
		}

		static void ValidateManifest(ToolConfig config, DirectoryReference? packageDir)
		{
			ToolManifestValidationResult result = ToolManifestValidator.Validate(config, packageDir);
			if (result.IsValid)
			{
				return;
			}

			string errors = String.Join(Environment.NewLine, result.Issues
				.Where(x => x.Severity == ToolManifestValidationSeverity.Error)
				.Select(x => $"{x.Path}: {x.Message}"));
			throw new InvalidDataException($"Tool manifest is invalid:{Environment.NewLine}{errors}");
		}

		static void CommitStagedFiles(IReadOnlyList<StagedFile> stagedFiles, DirectoryReference stagingDir, ref bool deleteStagingDir)
		{
			DirectoryReference rollbackDir = DirectoryReference.Combine(stagingDir, $".rollback-{Guid.NewGuid():N}");
			try
			{
				for (int idx = 0; idx < stagedFiles.Count; idx++)
				{
					StagedFile stagedFile = stagedFiles[idx];
					if (FileReference.Exists(stagedFile.DestinationFile))
					{
						DirectoryReference.CreateDirectory(rollbackDir);
						FileReference backupFile = FileReference.Combine(rollbackDir, $"backup-{idx}");
						MakeWritableIfExists(stagedFile.DestinationFile);
						File.Move(stagedFile.DestinationFile.FullName, backupFile.FullName);
						stagedFile.BackupFile = backupFile;
					}
					if (stagedFile.SourceFile != null && stagedFile.DestinationFile.Directory != null)
					{
						DirectoryReference.CreateDirectory(stagedFile.DestinationFile.Directory);
					}
					if (stagedFile.SourceFile != null)
					{
						File.Move(stagedFile.SourceFile.FullName, stagedFile.DestinationFile.FullName);
					}
					stagedFile.WasPromoted = true;
					if (stagedFile.SourceFile != null)
					{
						MakeWritableIfExists(stagedFile.DestinationFile);
					}
				}
			}
			catch (Exception exception)
			{
				List<Exception>? rollbackExceptions = null;
				for (int idx = stagedFiles.Count - 1; idx >= 0; idx--)
				{
					try
					{
						RestoreStagedFile(stagedFiles[idx], rollbackDir, idx);
					}
					catch (Exception rollbackException)
					{
						rollbackExceptions ??= new List<Exception>();
						rollbackExceptions.Add(rollbackException);
					}
				}
				if (rollbackExceptions != null)
				{
					deleteStagingDir = false;
					List<Exception> exceptions = new List<Exception> { exception };
					exceptions.AddRange(rollbackExceptions);
					throw new AggregateException($"VSIX import failed and rollback is incomplete. Recovery files were left in {stagingDir.FullName}.", exceptions);
				}
				throw;
			}
		}

		static void RestoreStagedFile(StagedFile stagedFile, DirectoryReference rollbackDir, int index)
		{
			if (!stagedFile.WasPromoted && stagedFile.BackupFile == null)
			{
				return;
			}

			if (FileReference.Exists(stagedFile.DestinationFile))
			{
				DirectoryReference.CreateDirectory(rollbackDir);
				FileReference discardedFile = FileReference.Combine(rollbackDir, $"discarded-{index}");
				MakeWritableIfExists(stagedFile.DestinationFile);
				File.Move(stagedFile.DestinationFile.FullName, discardedFile.FullName);
			}
			if (stagedFile.BackupFile != null && FileReference.Exists(stagedFile.BackupFile))
			{
				if (stagedFile.DestinationFile.Directory != null)
				{
					DirectoryReference.CreateDirectory(stagedFile.DestinationFile.Directory);
				}
				File.Move(stagedFile.BackupFile.FullName, stagedFile.DestinationFile.FullName);
			}
		}

		static ToolExtensionConfig AddExtension(ToolConfig config)
		{
			ToolExtensionConfig extension = new ToolExtensionConfig();
			config.ToolExtensions!.Add(extension);
			return extension;
		}

		sealed class StagedFile
		{
			public FileReference? SourceFile { get; }
			public FileReference DestinationFile { get; }
			public FileReference? BackupFile { get; set; }
			public bool WasPromoted { get; set; }

			public StagedFile(FileReference stagedFile, FileReference destinationFile)
			{
				SourceFile = stagedFile;
				DestinationFile = destinationFile;
			}

			StagedFile(FileReference destinationFile)
			{
				DestinationFile = destinationFile;
			}

			public static StagedFile Remove(FileReference destinationFile)
				=> new StagedFile(destinationFile);
		}

		static VsixExtensionMetadata ReadMetadata(ZipArchive archive, string vsixFileName)
		{
			ZipArchiveEntry? packageEntry = archive.GetEntry("extension/package.json");
			if (packageEntry == null)
			{
				throw new InvalidDataException($"{vsixFileName} is not a VS Code extension package. VS Code VSIX packages contain extension/package.json.");
			}

			using JsonDocument document = ReadMetadataDocument(packageEntry);
			JsonElement root = document.RootElement;
			if (root.ValueKind != JsonValueKind.Object)
			{
				throw new InvalidDataException("VSIX package.json must contain a JSON object.");
			}
			string publisher = GetRequiredString(root, "publisher");
			string name = GetRequiredString(root, "name");
			string version = GetRequiredString(root, "version");
			IReadOnlyDictionary<string, string> localizedStrings = ReadPackageLocalization(archive);
			string displayName = ResolvePackageString(GetOptionalString(root, "displayName") ?? name, localizedStrings)!;
			string? description = ResolvePackageString(GetOptionalString(root, "description"), localizedStrings);
			string? icon = GetOptionalString(root, "icon")?.Trim();
			return new VsixExtensionMetadata(publisher, name, version, displayName, description, icon);
		}

		static IReadOnlyDictionary<string, string> ReadPackageLocalization(ZipArchive archive)
		{
			ZipArchiveEntry? localizationEntry = archive.GetEntry("extension/package.nls.json") ?? archive.GetEntry("extension/package.nls.en.json");
			if (localizationEntry == null)
			{
				return new Dictionary<string, string>();
			}

			using JsonDocument document = ReadMetadataDocument(localizationEntry);
			if (document.RootElement.ValueKind != JsonValueKind.Object)
			{
				throw new InvalidDataException($"VSIX localization file {localizationEntry.FullName} must contain a JSON object.");
			}

			Dictionary<string, string> localizedStrings = new Dictionary<string, string>(StringComparer.Ordinal);
			foreach (JsonProperty property in document.RootElement.EnumerateObject())
			{
				if (property.Value.ValueKind == JsonValueKind.String)
				{
					localizedStrings[property.Name] = property.Value.GetString()!;
				}
			}
			return localizedStrings;
		}

		static JsonDocument ReadMetadataDocument(ZipArchiveEntry entry)
		{
			if (entry.Length > MaxMetadataUncompressedSize)
			{
				throw new InvalidDataException($"VSIX metadata is too large: {entry.FullName} is {entry.Length} bytes. The maximum supported size is {MaxMetadataUncompressedSize} bytes.");
			}

			using Stream sourceStream = entry.Open();
			using MemoryStream data = new MemoryStream((int)entry.Length);
			byte[] buffer = new byte[81920];
			long bytesRead = 0;
			while (true)
			{
				int count = sourceStream.Read(buffer, 0, buffer.Length);
				if (count == 0)
				{
					break;
				}

				bytesRead += count;
				if (bytesRead > MaxMetadataUncompressedSize)
				{
					throw new InvalidDataException($"VSIX metadata is too large: {entry.FullName}. The maximum supported size is {MaxMetadataUncompressedSize} bytes.");
				}
				data.Write(buffer, 0, count);
			}
			byte[] metadata = data.ToArray();
			int metadataOffset = metadata.Length >= 3 && metadata[0] == 0xef && metadata[1] == 0xbb && metadata[2] == 0xbf ? 3 : 0;
			try
			{
				return JsonDocument.Parse(metadata.AsMemory(metadataOffset));
			}
			catch (JsonException exception)
			{
				throw new InvalidDataException($"VSIX metadata file {entry.FullName} must contain valid JSON.", exception);
			}
		}

		static string? ResolvePackageString(string? value, IReadOnlyDictionary<string, string> localizedStrings)
		{
			if (value == null || value.Length < 3 || value[0] != '%' || value[^1] != '%')
			{
				return value;
			}

			string key = value[1..^1];
			return localizedStrings.TryGetValue(key, out string? localizedValue) ? localizedValue : value;
		}

		static string ExtractIcon(ZipArchive archive, string icon, DirectoryReference outputDir)
		{
			string normalizedIcon = NormalizeIconPath(icon);
			string entryName = $"extension/{normalizedIcon}";
			ZipArchiveEntry? iconEntry = archive.GetEntry(entryName);
			if (iconEntry == null)
			{
				throw new InvalidDataException($"VSIX icon entry was not found: {entryName}");
			}
			if (iconEntry.Length > MaxIconUncompressedSize)
			{
				throw new InvalidDataException($"VSIX icon is too large: {iconEntry.Length} bytes. The maximum supported size is {MaxIconUncompressedSize} bytes.");
			}

			FileReference iconFile = FileReference.Combine(outputDir, normalizedIcon);
			if (!iconFile.IsUnderDirectory(outputDir))
			{
				throw new InvalidDataException($"VSIX icon path must stay inside the package directory: {icon}");
			}
			if (iconFile.Directory != null)
			{
				DirectoryReference.CreateDirectory(iconFile.Directory);
			}
			MakeWritableIfExists(iconFile);
			ExtractIconWithSizeLimit(iconEntry, iconFile, icon);
			MakeWritableIfExists(iconFile);
			return normalizedIcon;
		}

		static string NormalizeIconPath(string icon)
		{
			string normalizedIcon = icon.Replace('\\', '/');
			if (HasInvalidPathCharacters(normalizedIcon))
			{
				throw new InvalidDataException($"VSIX icon path is invalid: {icon}");
			}
			if (normalizedIcon.StartsWith("/", StringComparison.Ordinal)
				|| IsDriveQualifiedPath(normalizedIcon)
				|| Path.IsPathRooted(normalizedIcon))
			{
				throw new InvalidDataException($"VSIX icon path must be relative: {icon}");
			}
			if (HasParentTraversal(normalizedIcon))
			{
				throw new InvalidDataException($"VSIX icon path must not contain parent traversal: {icon}");
			}

			List<string> segments = normalizedIcon
				.Split('/', StringSplitOptions.RemoveEmptyEntries)
				.Where(x => !x.Equals(".", StringComparison.Ordinal))
				.ToList();
			if (segments.Count == 0)
			{
				throw new InvalidDataException($"VSIX icon path must identify a file: {icon}");
			}
			return String.Join('/', segments);
		}

		static void ExtractIconWithSizeLimit(ZipArchiveEntry iconEntry, FileReference iconFile, string icon)
		{
			using Stream sourceStream = iconEntry.Open();
			using FileStream targetStream = new FileStream(iconFile.FullName, FileMode.Create, FileAccess.Write, FileShare.None);
			byte[] buffer = new byte[81920];
			long bytesWritten = 0;
			while (true)
			{
				int bytesRead = sourceStream.Read(buffer, 0, buffer.Length);
				if (bytesRead == 0)
				{
					return;
				}

				bytesWritten += bytesRead;
				if (bytesWritten > MaxIconUncompressedSize)
				{
					throw new InvalidDataException($"VSIX icon is too large: {icon}. The maximum supported size is {MaxIconUncompressedSize} bytes.");
				}
				targetStream.Write(buffer, 0, bytesRead);
			}
		}

		static bool IsDriveQualifiedPath(string path)
			=> path.Length >= 2 && Char.IsAsciiLetter(path[0]) && path[1] == ':';

		static bool IsSamePath(FileReference sourceFile, FileReference targetFile)
		{
			StringComparison comparison = OperatingSystem.IsWindows() || OperatingSystem.IsMacOS() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
			return String.Equals(Path.GetFullPath(sourceFile.FullName), Path.GetFullPath(targetFile.FullName), comparison);
		}

		static void MakeWritableIfExists(FileReference file)
		{
			if (!FileReference.Exists(file))
			{
				return;
			}

			FileAttributes attributes = File.GetAttributes(file.FullName);
			if ((attributes & FileAttributes.ReadOnly) != 0)
			{
				File.SetAttributes(file.FullName, attributes & ~FileAttributes.ReadOnly);
			}
		}

		static string GetRequiredString(JsonElement root, string propertyName)
		{
			string? value = GetOptionalString(root, propertyName);
			if (String.IsNullOrWhiteSpace(value))
			{
				throw new InvalidDataException($"VSIX package.json is missing required property '{propertyName}'.");
			}
			return value!.Trim();
		}

		static string? GetOptionalString(JsonElement root, string propertyName)
		{
			if (!root.TryGetProperty(propertyName, out JsonElement value) || value.ValueKind != JsonValueKind.String)
			{
				return null;
			}
			return value.GetString();
		}

		static bool HasParentTraversal(string path)
			=> path.Split('/', StringSplitOptions.RemoveEmptyEntries)
				.Any(x => x.Equals("..", StringComparison.Ordinal));

		static bool HasInvalidPathCharacters(string path)
		{
			foreach (char character in path)
			{
				if (Char.IsControl(character) || character is '"' or '<' or '>' or '|' or '*' or '?' or ':')
				{
					return true;
				}
			}
			return false;
		}
	}
}
