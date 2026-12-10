// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;

namespace UnrealToolbox
{
	/// <summary>
	/// A validated MSI installer declaration from a Toolbox manifest.
	/// </summary>
	public sealed record MsiInstallerDeclaration(
		ToolConfig Config,
		FileReference PackageFile,
		string ProductCode,
		string? UpgradeCode,
		FileReference? InstallHandoff = null);

	/// <summary>
	/// Reads MSI installer declarations from Toolbox manifests.
	/// </summary>
	public static class MsiInstallerManifest
	{
		/// <summary>
		/// Loads and validates an MSI installer declaration when one is present.
		/// Returns null when the manifest file or installer declaration is absent.
		/// </summary>
		public static MsiInstallerDeclaration? LoadIfPresent(FileReference manifestFile, DirectoryReference packageDir)
			=> LoadIfPresent(manifestFile, packageDir, ToolManifestJson.DeserializerOptions);

		/// <summary>
		/// Loads an MSI declaration for runtime use, ignoring unknown Tool Extension metadata.
		/// Installer and launch validation remain unchanged.
		/// </summary>
		public static MsiInstallerDeclaration? LoadForRuntimeIfPresent(FileReference manifestFile, DirectoryReference packageDir)
			=> LoadIfPresent(manifestFile, packageDir, ToolManifestJson.RuntimeDeserializerOptions);

		static MsiInstallerDeclaration? LoadIfPresent(FileReference manifestFile, DirectoryReference packageDir, JsonSerializerOptions deserializerOptions)
		{
			if (!FileReference.Exists(manifestFile))
			{
				return null;
			}

			byte[] manifestData = FileReference.ReadAllBytes(manifestFile);
			JsonDocument document;
			try
			{
				document = JsonDocument.Parse(manifestData, new JsonDocumentOptions
				{
					AllowTrailingCommas = deserializerOptions.AllowTrailingCommas,
					CommentHandling = deserializerOptions.ReadCommentHandling,
				});
			}
			catch (JsonException exception)
			{
				throw InvalidField("manifest", "must be valid JSON", exception);
			}

			using (document)
			{
				if (document.RootElement.ValueKind != JsonValueKind.Object)
				{
					throw InvalidField("manifest", "must be a JSON object", new JsonException("Manifest root must be a JSON object."));
				}

				JsonElement installerElement = default;
				string? installerPropertyName = null;
				int installerPropertyCount = 0;
				foreach (JsonProperty property in document.RootElement.EnumerateObject())
				{
					if (String.Equals(property.Name, "installer", StringComparison.OrdinalIgnoreCase))
					{
						installerElement = property.Value;
						installerPropertyName = property.Name;
						installerPropertyCount++;
					}
				}

				if (installerPropertyCount == 0)
				{
					return null;
				}

				if (installerPropertyCount != 1)
				{
					throw InvalidField("installer", "must occur exactly once");
				}
				if (!String.Equals(installerPropertyName, "installer", StringComparison.Ordinal))
				{
					throw InvalidField("installer", "must use its canonical spelling");
				}

				JsonElement runCommandElement = default;
				int runCommandPropertyCount = 0;
				foreach (JsonProperty property in document.RootElement.EnumerateObject())
				{
					if (String.Equals(property.Name, "installer", StringComparison.OrdinalIgnoreCase))
					{
						if (!String.Equals(property.Name, "installer", StringComparison.Ordinal))
						{
							throw InvalidField("installer", "must use its canonical spelling");
						}
					}
					else if (String.Equals(property.Name, "runCommand", StringComparison.OrdinalIgnoreCase))
					{
						runCommandElement = property.Value;
						runCommandPropertyCount++;
						if (!String.Equals(property.Name, "runCommand", StringComparison.Ordinal))
						{
							throw InvalidField("runCommand", "must use its canonical spelling");
						}
					}
					else if (String.Equals(property.Name, "installCommand", StringComparison.OrdinalIgnoreCase))
					{
						throw InvalidField("installCommand", "is not allowed with installer");
					}
					else if (String.Equals(property.Name, "updateCommand", StringComparison.OrdinalIgnoreCase))
					{
						throw InvalidField("updateCommand", "is not allowed with installer");
					}
					else if (String.Equals(property.Name, "uninstallCommand", StringComparison.OrdinalIgnoreCase))
					{
						throw InvalidField("uninstallCommand", "is not allowed with installer");
					}
				}

				if (runCommandPropertyCount != 1)
				{
					throw InvalidField("runCommand", "must occur exactly once");
				}

				ValidateInstallerElement(installerElement);
				ValidateRunCommandElement(runCommandElement);
			}

			ToolConfig config;
			try
			{
				config = JsonSerializer.Deserialize<ToolConfig>(manifestData, deserializerOptions)
					?? throw InvalidField("installer", "manifest must deserialize to an object");
			}
			catch (JsonException exception)
			{
				string field = GetJsonExceptionField(exception);
				throw InvalidField(field, exception.Message, exception);
			}

			ToolInstallerConfig? installer = config.Installer;
			if (installer == null)
			{
				throw InvalidField("installer", "must be an object");
			}
			if (!String.Equals(installer.Type, "msi", StringComparison.Ordinal))
			{
				throw InvalidField("installer.type", "must be exactly 'msi'");
			}
			if (!MsiProductCode.TryNormalize(installer.ProductCode, out string productCode))
			{
				throw InvalidField("installer.productCode", "must be a non-empty MSI ProductCode GUID");
			}
			string? upgradeCode = null;
			if (installer.UpgradeCode != null && !MsiProductCode.TryNormalize(installer.UpgradeCode, out upgradeCode))
			{
				throw InvalidField("installer.upgradeCode", "must be a non-empty MSI UpgradeCode GUID");
			}
			if (config.RunCommand == null)
			{
				throw InvalidField("runCommand", "must be present");
			}

			FileReference? packageFile = ResolvePackageFile(installer.Path, packageDir);
			if (packageFile == null)
			{
				throw InvalidField("installer.path", "must be an existing contained relative .msi file");
			}

			FileReference? installHandoff = null;
			if (installer.InstallHandoff != null)
			{
				installHandoff = ResolvePackageFile(installer.InstallHandoff, packageDir, ".exe");
				if (installHandoff == null || !config.ManualInstall || config.RequiresElevation || config.Hidden)
				{
					throw InvalidField("installer.installHandoff", "requires a contained .exe, manualInstall=true, requiresElevation=false and hidden=false");
				}
			}
			if (installer.InstallHandoffProbe && (installHandoff == null || upgradeCode == null))
			{
				throw InvalidField("installer.installHandoffProbe", "requires installHandoff and upgradeCode");
			}
			if (installer.RequiresToolbox && (!config.ManualInstall || config.RequiresElevation || config.Hidden || installer.InstallHandoff != null))
			{
				throw InvalidField("installer.requiresToolbox", "requires manualInstall=true, requiresElevation=false, hidden=false and no installHandoff");
			}
			return new MsiInstallerDeclaration(config, packageFile, productCode, upgradeCode, installHandoff);
		}

		static void ValidateInstallerElement(JsonElement installerElement)
		{
			if (installerElement.ValueKind != JsonValueKind.Object)
			{
				throw InvalidField("installer", "must be a non-null object");
			}

			JsonElement typeElement = default;
			JsonElement pathElement = default;
			JsonElement productCodeElement = default;
			JsonElement upgradeCodeElement = default;
			bool hasType = false;
			bool hasPath = false;
			bool hasProductCode = false;
			bool hasUpgradeCode = false;
			bool hasInstallHandoff = false;
			bool hasInstallHandoffProbe = false;
			bool hasNativeRepair = false;
			bool hasRequiresToolbox = false;
			foreach (JsonProperty property in installerElement.EnumerateObject())
			{
				if (String.Equals(property.Name, "type", StringComparison.OrdinalIgnoreCase))
				{
					if (hasType)
					{
						throw InvalidField("installer.type", "must occur exactly once");
					}
					if (!String.Equals(property.Name, "type", StringComparison.Ordinal))
					{
						throw InvalidField("installer.type", "must use its canonical spelling");
					}
					typeElement = property.Value;
					hasType = true;
				}
				else if (String.Equals(property.Name, "path", StringComparison.OrdinalIgnoreCase))
				{
					if (hasPath)
					{
						throw InvalidField("installer.path", "must occur exactly once");
					}
					if (!String.Equals(property.Name, "path", StringComparison.Ordinal))
					{
						throw InvalidField("installer.path", "must use its canonical spelling");
					}
					pathElement = property.Value;
					hasPath = true;
				}
				else if (String.Equals(property.Name, "productCode", StringComparison.OrdinalIgnoreCase))
				{
					if (hasProductCode)
					{
						throw InvalidField("installer.productCode", "must occur exactly once");
					}
					if (!String.Equals(property.Name, "productCode", StringComparison.Ordinal))
					{
						throw InvalidField("installer.productCode", "must use its canonical spelling");
					}
					productCodeElement = property.Value;
					hasProductCode = true;
				}
				else if (String.Equals(property.Name, "upgradeCode", StringComparison.OrdinalIgnoreCase))
				{
					if (hasUpgradeCode)
					{
						throw InvalidField("installer.upgradeCode", "must occur at most once");
					}
					if (!String.Equals(property.Name, "upgradeCode", StringComparison.Ordinal))
					{
						throw InvalidField("installer.upgradeCode", "must use its canonical spelling");
					}
					upgradeCodeElement = property.Value;
					hasUpgradeCode = true;
				}
				else if (String.Equals(property.Name, "requiresToolbox", StringComparison.OrdinalIgnoreCase))
				{
					if (hasRequiresToolbox || property.Name != "requiresToolbox" || property.Value.ValueKind is not (JsonValueKind.True or JsonValueKind.False))
					{
						throw InvalidField("installer.requiresToolbox", "must occur at most once as a boolean with canonical spelling");
					}
					hasRequiresToolbox = true;
				}
				else if (String.Equals(property.Name, "nativeRepair", StringComparison.OrdinalIgnoreCase))
				{
					if (hasNativeRepair || property.Name != "nativeRepair" || property.Value.ValueKind is not (JsonValueKind.True or JsonValueKind.False))
					{
						throw InvalidField("installer.nativeRepair", "must occur at most once as a boolean with canonical spelling");
					}
					hasNativeRepair = true;
				}
				else if (String.Equals(property.Name, "installHandoffProbe", StringComparison.OrdinalIgnoreCase))
				{
					if (hasInstallHandoffProbe || property.Name != "installHandoffProbe" || property.Value.ValueKind is not (JsonValueKind.True or JsonValueKind.False))
					{
						throw InvalidField("installer.installHandoffProbe", "must occur at most once as a boolean with canonical spelling");
					}
					hasInstallHandoffProbe = true;
				}
				else if (String.Equals(property.Name, "installHandoff", StringComparison.OrdinalIgnoreCase))
				{
					if (hasInstallHandoff || property.Name != "installHandoff")
					{
						throw InvalidField("installer.installHandoff", "must occur at most once with canonical spelling");
					}
					RequireString("installer.installHandoff", property.Value);
					hasInstallHandoff = true;
				}
				else
				{
					throw InvalidField($"installer.{property.Name}", "is not allowed");
				}
			}

			if (!hasType)
			{
				throw InvalidField("installer.type", "is required");
			}
			if (!hasPath)
			{
				throw InvalidField("installer.path", "is required");
			}
			if (!hasProductCode)
			{
				throw InvalidField("installer.productCode", "is required");
			}
			RequireString("installer.type", typeElement);
			RequireString("installer.path", pathElement);
			RequireString("installer.productCode", productCodeElement);
			if (hasUpgradeCode)
			{
				RequireString("installer.upgradeCode", upgradeCodeElement);
			}
		}

		static void ValidateRunCommandElement(JsonElement runCommandElement)
		{
			if (runCommandElement.ValueKind == JsonValueKind.Object)
			{
				ValidateLaunchLeaf(runCommandElement);
				return;
			}

			if (runCommandElement.ValueKind != JsonValueKind.Array || runCommandElement.GetArrayLength() == 0)
			{
				throw InvalidField("runCommand", "must be an object or non-empty array");
			}

			foreach (JsonElement element in runCommandElement.EnumerateArray())
			{
				if (element.ValueKind != JsonValueKind.Object)
				{
					throw InvalidField("runCommand", "array entries must be objects");
				}
				ValidateLaunchLeaf(element);
			}
		}

		static void ValidateLaunchLeaf(JsonElement leaf)
		{
			int fileNameCount = 0;
			foreach (JsonProperty property in leaf.EnumerateObject())
			{
				if (String.Equals(property.Name, "arguments", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.Array && property.Value.ValueKind != JsonValueKind.Null)
					{
						throw InvalidField("runCommand.arguments", "must be an array");
					}
					continue;
				}
				if (String.Equals(property.Name, "workingDirectory", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.String)
					{
						throw InvalidField("runCommand.workingDirectory", "must be a string");
					}
					continue;
				}
				if (String.Equals(property.Name, "workspaceTool", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.True && property.Value.ValueKind != JsonValueKind.False)
					{
						throw InvalidField("runCommand.workspaceTool", "must be a boolean");
					}
					continue;
				}
				if (String.Equals(property.Name, "requiredProjectPaths", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.Array)
					{
						throw InvalidField("runCommand.requiredProjectPaths", "must be an array");
					}
					continue;
				}
				if (String.Equals(property.Name, "name", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.String)
					{
						throw InvalidField("runCommand.name", "must be a string");
					}
					continue;
				}
				if (!String.Equals(property.Name, "fileName", StringComparison.OrdinalIgnoreCase))
				{
					continue;
				}

				fileNameCount++;
				if (fileNameCount != 1)
				{
					throw InvalidField("runCommand.fileName", "must occur exactly once");
				}
				if (!String.Equals(property.Name, "fileName", StringComparison.Ordinal))
				{
					throw InvalidField("runCommand.fileName", "must use its canonical spelling");
				}
				RequireString("runCommand.fileName", property.Value);
				if (String.IsNullOrWhiteSpace(property.Value.GetString()))
				{
					throw InvalidField("runCommand.fileName", "must contain a non-whitespace character");
				}
			}

			if (fileNameCount != 1)
			{
				throw InvalidField("runCommand.fileName", "is required exactly once on every launch leaf");
			}
		}

		static void RequireString(string field, JsonElement value)
		{
			if (value.ValueKind != JsonValueKind.String)
			{
				throw InvalidField(field, "must be a string");
			}
		}

		static FileReference? ResolvePackageFile(string? path, DirectoryReference packageDir, string extension = ".msi")
		{
			if (String.IsNullOrWhiteSpace(path)
				|| path.Contains('\\', StringComparison.Ordinal)
				|| path.StartsWith("/", StringComparison.Ordinal)
				|| Path.IsPathRooted(path)
				|| path.IndexOf(':') >= 0
				|| !path.EndsWith(extension, StringComparison.Ordinal))
			{
				return null;
			}

			if (path.Split('/').Any(segment => segment.StartsWith("..", StringComparison.Ordinal)
				&& segment.All(character => character == '.' || character == ' ')))
			{
				return null;
			}

			FileReference packageFile;
			try
			{
				packageFile = FileReference.Combine(packageDir, path);
			}
			catch (ArgumentException)
			{
				return null;
			}

			if (!packageFile.IsUnderDirectory(packageDir) || !FileReference.Exists(packageFile))
			{
				return null;
			}

			if (extension == ".exe")
			{
				for (string? current = packageFile.FullName; current != null; current = Path.GetDirectoryName(current))
				{
					if ((File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0)
					{
						return null;
					}
				}
			}
			return packageFile;
		}

		static string GetJsonExceptionField(JsonException exception)
		{
			return String.IsNullOrWhiteSpace(exception.Path) ? "manifest" : exception.Path!;
		}

		static InvalidDataException InvalidField(string field, string reason, Exception? innerException = null)
		{
			string message = $"MSI installer manifest has invalid field '{field}': {reason}";
			return innerException == null
				? new InvalidDataException(message)
				: new InvalidDataException(message, innerException);
		}
	}
}
