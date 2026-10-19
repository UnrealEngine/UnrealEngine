// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;

namespace UnrealToolbox
{
	/// <summary>
	/// Authoring helpers for Toolbox tool manifests.
	/// </summary>
	public static class ToolManifestAuthoring
	{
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
