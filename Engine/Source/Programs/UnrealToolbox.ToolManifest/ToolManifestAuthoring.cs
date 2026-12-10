// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO.Compression;
using EpicGames.Core;

namespace UnrealToolbox
{
	/// <summary>
	/// Authoring helpers for Toolbox tool manifests.
	/// </summary>
	public static class ToolManifestAuthoring
	{
		/// <summary>Creates the narrow fixed-adapter contract without catalog-supplied installation commands.</summary>
		public static ToolOwnedToolDescriptor CreateFixedAdapterDescriptor(string id, string revision, string name, string description,
			string platform, string adapterId, string ownerName, string sourceName, string setupUrl, string? managementUrl = null)
		{
			ToolOwnedToolDescriptor descriptor = new ToolOwnedToolDescriptor
			{
				ContractVersion = 2, Id = id, Revision = revision, Name = name, Description = description,
				Platform = platform, LifecycleOwner = "tool",
				ExternalInstallation = new ToolExternalInstallationConfig
				{
					AdapterId = adapterId, OwnerName = ownerName, SourceName = sourceName, SetupUrl = setupUrl, ManagementUrl = managementUrl ?? setupUrl,
				},
				RunCommand = new ToolCommand { FileName = adapterId },
			};
			ThrowIfInvalid(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor));
			return descriptor;
		}

		/// <summary>
		/// Validates and atomically writes tool-owned integration metadata without installing the application.
		/// </summary>
		public static void WriteToolOwnedDescriptor(FileReference file, ToolOwnedToolDescriptor descriptor)
		{
			ThrowIfInvalid(ToolManifestValidator.ValidateToolOwnedDescriptor(descriptor));
			ToolManifestJson.SaveToolOwnedDescriptor(file, descriptor);
		}

		/// <summary>
		/// Creates a manifest package when one does not exist, recovering a pending manifest transaction first.
		/// </summary>
		public static FileReference InitPackage(DirectoryReference packageDir)
		{
			DirectoryReference.CreateDirectory(packageDir);
			FileReference manifestFile = ToolManifestJson.GetManifestFile(packageDir);
			if (!FileReference.Exists(manifestFile))
			{
				ToolConfig config = ToolManifestJson.LoadOrCreate(packageDir);
				if (!FileReference.Exists(manifestFile))
				{
					ToolManifestJson.Save(manifestFile, config);
				}
			}
			return manifestFile;
		}

		/// <summary>Creates a managed application manifest from an existing packaged executable.</summary>
		public static FileReference InitApplicationPackage(DirectoryReference packageDir, string executable, string? commandAlias = null,
			string? startMenuName = null, string? workingDirectory = null, IReadOnlyList<string>? arguments = null)
		{
			FileReference manifestFile = ToolManifestJson.GetManifestFile(packageDir);
			if (FileReference.Exists(manifestFile) || File.Exists(manifestFile.FullName + ".incoming"))
			{
				throw new IOException("Toolbox.json or its pending transaction already exists. Edit the existing manifest and run manifest validate.");
			}
			executable = NormalizePackagePath(packageDir, executable, isDirectory: false);
			if (workingDirectory != null)
			{
				workingDirectory = NormalizePackagePath(packageDir, workingDirectory, isDirectory: true);
			}
			ToolCommand command = new ToolCommand
			{
				FileName = executable,
				WorkingDirectory = workingDirectory,
				Arguments = arguments?.ToList(),
			};
			ToolConfig config = new ToolConfig
			{
				RunCommand = command,
				Launchers = new Dictionary<string, ToolLauncher>
				{
					["main"] = new ToolLauncher { Command = command, CommandAlias = commandAlias, StartMenuName = startMenuName },
				},
			};
			ThrowIfInvalid(config, packageDir);
			ToolManifestJson.Save(manifestFile, config);
			return manifestFile;
		}

		/// <summary>Validates a staged package and creates a new ZIP with its contents at the archive root.</summary>
		public static ToolManifestValidationResult PackPackage(DirectoryReference packageDir, FileReference outputFile)
		{
			if (!outputFile.HasExtension(".zip"))
			{
				throw new ArgumentException("The package output must have a .zip extension.", nameof(outputFile));
			}
			if (outputFile.IsUnderDirectory(packageDir))
			{
				throw new ArgumentException("Write the ZIP outside the package directory.", nameof(outputFile));
			}
			if (FileReference.Exists(outputFile))
			{
				throw new IOException($"Output already exists: {outputFile.FullName}. Select a new output file.");
			}
			ToolLaunchPaths.ValidateExistingPath(packageDir.FullName);
			ValidatePackageTree(packageDir.FullName);
			FileReference manifestFile = ToolManifestJson.GetManifestFile(packageDir);
			if (!FileReference.Exists(manifestFile))
			{
				throw new FileNotFoundException("Place Toolbox.json at the package root. Use manifest init to create it.", manifestFile.FullName);
			}
			if (File.Exists(manifestFile.FullName + ".incoming"))
			{
				throw new IOException("A Toolbox.json transaction is pending. Complete manifest recovery before packaging.");
			}
			ToolManifestValidationResult validation = ToolManifestValidator.Validate(ToolManifestJson.Load(manifestFile), packageDir);
			ThrowIfInvalid(validation);

			DirectoryReference outputDir = outputFile.Directory;
			DirectoryInfo? existingParent = new DirectoryInfo(outputDir.FullName);
			while (existingParent != null && !existingParent.Exists)
			{
				existingParent = existingParent.Parent;
			}
			if (existingParent != null)
			{
				ToolLaunchPaths.ValidateExistingPath(existingParent.FullName);
			}
			DirectoryReference.CreateDirectory(outputDir);
			string temporaryFile = Path.Combine(outputDir.FullName, $".{outputFile.GetFileName()}.{Guid.NewGuid():N}.tmp");
			try
			{
				ZipFile.CreateFromDirectory(packageDir.FullName, temporaryFile, CompressionLevel.Optimal, includeBaseDirectory: false);
				File.Move(temporaryFile, outputFile.FullName, overwrite: false);
			}
			finally
			{
				File.Delete(temporaryFile);
			}
			return validation;
		}

		static string NormalizePackagePath(DirectoryReference packageDir, string path, bool isDirectory)
		{
			string normalized = path.Replace('\\', '/');
			if (String.IsNullOrWhiteSpace(normalized) || normalized.StartsWith('/') || normalized.Contains(':')
				|| normalized.Split('/').Any(part => part.Length == 0 || part == ".."))
			{
				throw new ArgumentException($"Use a relative path inside the package: {path}");
			}
			string fullPath = Path.GetFullPath(Path.Combine(packageDir.FullName, normalized));
			bool exists = isDirectory ? Directory.Exists(fullPath) : File.Exists(fullPath);
			if (!exists)
			{
				throw new FileNotFoundException($"The declared package path does not exist: {normalized}", fullPath);
			}
			ToolLaunchPaths.ValidateExistingPath(fullPath);
			return normalized;
		}

		static void ValidatePackageTree(string directory)
		{
			foreach (FileSystemInfo entry in new DirectoryInfo(directory).EnumerateFileSystemInfos())
			{
				if ((entry.Attributes & FileAttributes.ReparsePoint) != 0)
				{
					throw new InvalidDataException($"The ZIP packer cannot preserve links: {entry.FullName}. Stage regular files instead.");
				}
				if (entry.Name.Contains('\\') || entry.Name.Contains(':'))
				{
					throw new InvalidDataException($"The archive entry has a non-portable path: {entry.FullName}");
				}
				if (entry is DirectoryInfo child)
				{
					ValidatePackageTree(child.FullName);
				}
			}
		}

		/// <summary>
		/// Adds or updates a tool extension declaration.
		/// </summary>
		public static ToolExtensionConfig AddOrUpdateExtension(DirectoryReference packageDir, ToolExtensionConfig extension)
			=> AddOrUpdateExtension(packageDir, extension, updatePolicy: true, updateManagement: true);

		/// <summary>
		/// Adds or updates a tool extension declaration while optionally retaining its existing policy and management values.
		/// </summary>
		public static ToolExtensionConfig AddOrUpdateExtension(DirectoryReference packageDir, ToolExtensionConfig extension, bool updatePolicy, bool updateManagement)
		{
			ArgumentNullException.ThrowIfNull(extension);
			ThrowIfDuplicateParameterKeys(extension.Parameters, nameof(extension));
			DirectoryReference.CreateDirectory(packageDir);
			ToolConfig config = ToolManifestJson.LoadOrCreate(packageDir);
			config.ToolExtensions ??= new List<ToolExtensionConfig>();

			ToolExtensionConfig? existing = config.ToolExtensions.FirstOrDefault(x => x != null
				&& String.Equals(x.Host?.Trim(), extension.Host?.Trim(), StringComparison.OrdinalIgnoreCase)
				&& String.Equals(x.Kind?.Trim(), extension.Kind?.Trim(), StringComparison.OrdinalIgnoreCase)
				&& String.Equals(x.Id?.Trim(), extension.Id?.Trim(), StringComparison.OrdinalIgnoreCase));
			bool isNew = existing == null;
			existing ??= AddExtension(config);

			CopyExtension(extension, existing, updatePolicy || isNew, updateManagement || isNew);
			ThrowIfInvalid(config, packageDir);
			ToolManifestJson.Save(ToolManifestJson.GetManifestFile(packageDir), config);
			return existing;
		}

		/// <summary>
		/// Adds or updates a Claude Code plugin declaration.
		/// </summary>
		public static ToolExtensionConfig AddOrUpdateClaudePlugin(DirectoryReference packageDir, string pluginId, string? displayName, string? description, string? version, string policy, string? marketplaceName, string? marketplaceUrl = null, string? scope = null)
		{
			if (String.IsNullOrWhiteSpace(pluginId))
			{
				throw new ArgumentException("Claude plugin id is required.", nameof(pluginId));
			}
			if (pluginId.Contains('@', StringComparison.Ordinal))
			{
				throw new ArgumentException("Claude plugin id should be the bundle id only. Specify a marketplace name separately for a non-default marketplace.", nameof(pluginId));
			}
			if (!IsKnownPolicy(policy))
			{
				throw new ArgumentException("Claude plugin policy must be optional, recommended, or required.", nameof(policy));
			}
			if (!String.IsNullOrWhiteSpace(scope) && !scope.Equals("user", StringComparison.OrdinalIgnoreCase))
			{
				throw new ArgumentException("Claude plugin install currently supports only user scope through Toolbox.", nameof(scope));
			}

			ToolExtensionConfig extension = new ToolExtensionConfig
			{
				Host = "claudeCode",
				Kind = "claudePlugin",
				Id = pluginId,
				DisplayName = displayName,
				Description = description,
				Version = version,
				Policy = policy,
				Management = "install",
			};
			if (!String.IsNullOrWhiteSpace(marketplaceName) || !String.IsNullOrWhiteSpace(marketplaceUrl) || !String.IsNullOrWhiteSpace(scope))
			{
				extension.Parameters = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
				{
				};
				if (!String.IsNullOrWhiteSpace(marketplaceName))
				{
					extension.Parameters["marketplaceName"] = marketplaceName!;
				}
				if (!String.IsNullOrWhiteSpace(marketplaceUrl))
				{
					extension.Parameters["marketplaceUrl"] = marketplaceUrl!;
				}
				if (!String.IsNullOrWhiteSpace(scope))
				{
					extension.Parameters["scope"] = scope!;
				}
			}

			return AddOrUpdateExtension(packageDir, extension);
		}

		static ToolExtensionConfig AddExtension(ToolConfig config)
		{
			ToolExtensionConfig extension = new ToolExtensionConfig();
			config.ToolExtensions!.Add(extension);
			return extension;
		}

		static void CopyExtension(ToolExtensionConfig source, ToolExtensionConfig target, bool updatePolicy, bool updateManagement)
		{
			target.Host = source.Host;
			target.Kind = source.Kind;
			target.Id = source.Id;
			if (source.DisplayName != null)
			{
				target.DisplayName = source.DisplayName;
			}
			if (source.Description != null)
			{
				target.Description = source.Description;
			}
			if (source.Icon != null)
			{
				target.Icon = source.Icon;
			}
			if (updatePolicy && source.Policy != null)
			{
				target.Policy = source.Policy;
			}
			if (updateManagement && source.Management != null)
			{
				target.Management = source.Management;
			}
			if (source.Version != null)
			{
				target.Version = source.Version;
			}
			if (source.Profile != null)
			{
				target.Profile = source.Profile;
			}
			if (source.Parameters != null)
			{
				Dictionary<string, string> parameters = target.Parameters ?? new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
				foreach (KeyValuePair<string, string> parameter in source.Parameters)
				{
					string? existingKey = parameters.Keys.FirstOrDefault(x => x.Equals(parameter.Key, StringComparison.OrdinalIgnoreCase));
					parameters[existingKey ?? parameter.Key] = parameter.Value;
				}
				target.Parameters = parameters;
			}
			if (source.SourcePath != null)
			{
				target.SourcePath = source.SourcePath;
			}
			if (source.SetupUrl != null)
			{
				target.SetupUrl = source.SetupUrl;
			}
			if (source.SupportUrl != null)
			{
				target.SupportUrl = source.SupportUrl;
			}
		}

		static void ThrowIfDuplicateParameterKeys(Dictionary<string, string>? parameters, string parameterName)
		{
			if (parameters == null)
			{
				return;
			}

			HashSet<string> parameterKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (string key in parameters.Keys)
			{
				if (!parameterKeys.Add(key))
				{
					throw new ArgumentException("Parameter keys must be unique without regard to case.", parameterName);
				}
			}
		}

		static void ThrowIfInvalid(ToolConfig config, DirectoryReference packageDir)
			=> ThrowIfInvalid(ToolManifestValidator.Validate(config, packageDir));

		static void ThrowIfInvalid(ToolManifestValidationResult result)
		{
			if (result.IsValid)
			{
				return;
			}

			string errors = String.Join(Environment.NewLine, result.Issues
				.Where(x => x.Severity == ToolManifestValidationSeverity.Error)
				.Select(x => $"{x.Path}: {x.Message}"));
			throw new InvalidDataException($"Tool manifest is invalid:{Environment.NewLine}{errors}");
		}

		static bool IsKnownPolicy(string? value)
			=> value != null
				&& (value.Equals("optional", StringComparison.OrdinalIgnoreCase)
					|| value.Equals("recommended", StringComparison.OrdinalIgnoreCase)
					|| value.Equals("required", StringComparison.OrdinalIgnoreCase));
	}
}
