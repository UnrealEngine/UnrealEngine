// Copyright Epic Games, Inc. All Rights Reserved.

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
		string ProductCode);

	/// <summary>
	/// Reads MSI installer declarations from Toolbox manifests.
	/// </summary>
	public static class MsiInstallerManifest
	{
		/// <summary>
		/// Loads an MSI installer declaration when the manifest explicitly contains one.
		/// </summary>
		public static MsiInstallerDeclaration? LoadIfPresent(FileReference manifestFile, DirectoryReference packageDir)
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
					AllowTrailingCommas = ToolManifestJson.DeserializerOptions.AllowTrailingCommas,
					CommentHandling = ToolManifestJson.DeserializerOptions.ReadCommentHandling,
				});
			}
			catch (JsonException)
			{
				return null;
			}

			using (document)
			{
				if (document.RootElement.ValueKind != JsonValueKind.Object)
				{
					return null;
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
					throw InvalidField(manifestFile, "installer", "must occur exactly once");
				}
				if (!String.Equals(installerPropertyName, "installer", StringComparison.Ordinal))
				{
					throw InvalidField(manifestFile, "installer", "must use its canonical spelling");
				}

				JsonElement runCommandElement = default;
				int runCommandPropertyCount = 0;
				foreach (JsonProperty property in document.RootElement.EnumerateObject())
				{
					if (String.Equals(property.Name, "installer", StringComparison.OrdinalIgnoreCase))
					{
						if (!String.Equals(property.Name, "installer", StringComparison.Ordinal))
						{
							throw InvalidField(manifestFile, "installer", "must use its canonical spelling");
						}
					}
					else if (String.Equals(property.Name, "runCommand", StringComparison.OrdinalIgnoreCase))
					{
						runCommandElement = property.Value;
						runCommandPropertyCount++;
						if (!String.Equals(property.Name, "runCommand", StringComparison.Ordinal))
						{
							throw InvalidField(manifestFile, "runCommand", "must use its canonical spelling");
						}
					}
					else if (String.Equals(property.Name, "installCommand", StringComparison.OrdinalIgnoreCase))
					{
						throw InvalidField(manifestFile, "installCommand", "is not allowed with installer");
					}
					else if (String.Equals(property.Name, "updateCommand", StringComparison.OrdinalIgnoreCase))
					{
						throw InvalidField(manifestFile, "updateCommand", "is not allowed with installer");
					}
					else if (String.Equals(property.Name, "uninstallCommand", StringComparison.OrdinalIgnoreCase))
					{
						throw InvalidField(manifestFile, "uninstallCommand", "is not allowed with installer");
					}
				}

				if (runCommandPropertyCount != 1)
				{
					throw InvalidField(manifestFile, "runCommand", "must occur exactly once");
				}

				ValidateInstallerElement(manifestFile, installerElement);
				ValidateRunCommandElement(manifestFile, runCommandElement);
			}

			ToolConfig config;
			try
			{
				config = JsonSerializer.Deserialize<ToolConfig>(manifestData, ToolManifestJson.DeserializerOptions)
					?? throw InvalidField(manifestFile, "installer", "manifest must deserialize to an object");
			}
			catch (JsonException exception)
			{
				string field = GetJsonExceptionField(exception);
				throw InvalidField(manifestFile, field, exception.Message, exception);
			}

			ToolInstallerConfig? installer = config.Installer;
			if (installer == null)
			{
				throw InvalidField(manifestFile, "installer", "must be an object");
			}
			if (!String.Equals(installer.Type, "msi", StringComparison.Ordinal))
			{
				throw InvalidField(manifestFile, "installer.type", "must be exactly 'msi'");
			}
			if (!MsiProductCode.TryNormalize(installer.ProductCode, out string productCode))
			{
				throw InvalidField(manifestFile, "installer.productCode", "must be a non-empty MSI ProductCode GUID");
			}
			if (config.RunCommand == null)
			{
				throw InvalidField(manifestFile, "runCommand", "must be present");
			}

			FileReference? packageFile = ResolvePackageFile(installer.Path, packageDir);
			if (packageFile == null)
			{
				throw InvalidField(manifestFile, "installer.path", "must be an existing contained relative .msi file");
			}

			return new MsiInstallerDeclaration(config, packageFile, productCode);
		}

		static void ValidateInstallerElement(FileReference manifestFile, JsonElement installerElement)
		{
			if (installerElement.ValueKind != JsonValueKind.Object)
			{
				throw InvalidField(manifestFile, "installer", "must be a non-null object");
			}

			JsonElement typeElement = default;
			JsonElement pathElement = default;
			JsonElement productCodeElement = default;
			bool hasType = false;
			bool hasPath = false;
			bool hasProductCode = false;
			foreach (JsonProperty property in installerElement.EnumerateObject())
			{
				if (String.Equals(property.Name, "type", StringComparison.OrdinalIgnoreCase))
				{
					if (hasType)
					{
						throw InvalidField(manifestFile, "installer.type", "must occur exactly once");
					}
					if (!String.Equals(property.Name, "type", StringComparison.Ordinal))
					{
						throw InvalidField(manifestFile, "installer.type", "must use its canonical spelling");
					}
					typeElement = property.Value;
					hasType = true;
				}
				else if (String.Equals(property.Name, "path", StringComparison.OrdinalIgnoreCase))
				{
					if (hasPath)
					{
						throw InvalidField(manifestFile, "installer.path", "must occur exactly once");
					}
					if (!String.Equals(property.Name, "path", StringComparison.Ordinal))
					{
						throw InvalidField(manifestFile, "installer.path", "must use its canonical spelling");
					}
					pathElement = property.Value;
					hasPath = true;
				}
				else if (String.Equals(property.Name, "productCode", StringComparison.OrdinalIgnoreCase))
				{
					if (hasProductCode)
					{
						throw InvalidField(manifestFile, "installer.productCode", "must occur exactly once");
					}
					if (!String.Equals(property.Name, "productCode", StringComparison.Ordinal))
					{
						throw InvalidField(manifestFile, "installer.productCode", "must use its canonical spelling");
					}
					productCodeElement = property.Value;
					hasProductCode = true;
				}
				else
				{
					throw InvalidField(manifestFile, $"installer.{property.Name}", "is not allowed");
				}
			}

			if (!hasType)
			{
				throw InvalidField(manifestFile, "installer.type", "is required");
			}
			if (!hasPath)
			{
				throw InvalidField(manifestFile, "installer.path", "is required");
			}
			if (!hasProductCode)
			{
				throw InvalidField(manifestFile, "installer.productCode", "is required");
			}
			RequireString(manifestFile, "installer.type", typeElement);
			RequireString(manifestFile, "installer.path", pathElement);
			RequireString(manifestFile, "installer.productCode", productCodeElement);
		}

		static void ValidateRunCommandElement(FileReference manifestFile, JsonElement runCommandElement)
		{
			if (runCommandElement.ValueKind == JsonValueKind.Object)
			{
				ValidateLaunchLeaf(manifestFile, runCommandElement);
				return;
			}

			if (runCommandElement.ValueKind != JsonValueKind.Array || runCommandElement.GetArrayLength() == 0)
			{
				throw InvalidField(manifestFile, "runCommand", "must be an object or non-empty array");
			}

			foreach (JsonElement element in runCommandElement.EnumerateArray())
			{
				if (element.ValueKind != JsonValueKind.Object)
				{
					throw InvalidField(manifestFile, "runCommand", "array entries must be objects");
				}
				ValidateLaunchLeaf(manifestFile, element);
			}
		}

		static void ValidateLaunchLeaf(FileReference manifestFile, JsonElement leaf)
		{
			int fileNameCount = 0;
			foreach (JsonProperty property in leaf.EnumerateObject())
			{
				if (String.Equals(property.Name, "arguments", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.Array && property.Value.ValueKind != JsonValueKind.Null)
					{
						throw InvalidField(manifestFile, "runCommand.arguments", "must be an array");
					}
					continue;
				}
				if (String.Equals(property.Name, "workingDirectory", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.String)
					{
						throw InvalidField(manifestFile, "runCommand.workingDirectory", "must be a string");
					}
					continue;
				}
				if (String.Equals(property.Name, "workspaceTool", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.True && property.Value.ValueKind != JsonValueKind.False)
					{
						throw InvalidField(manifestFile, "runCommand.workspaceTool", "must be a boolean");
					}
					continue;
				}
				if (String.Equals(property.Name, "requiredProjectPaths", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.Array)
					{
						throw InvalidField(manifestFile, "runCommand.requiredProjectPaths", "must be an array");
					}
					continue;
				}
				if (String.Equals(property.Name, "name", StringComparison.OrdinalIgnoreCase))
				{
					if (property.Value.ValueKind != JsonValueKind.String)
					{
						throw InvalidField(manifestFile, "runCommand.name", "must be a string");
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
					throw InvalidField(manifestFile, "runCommand.fileName", "must occur exactly once");
				}
				if (!String.Equals(property.Name, "fileName", StringComparison.Ordinal))
				{
					throw InvalidField(manifestFile, "runCommand.fileName", "must use its canonical spelling");
				}
				RequireString(manifestFile, "runCommand.fileName", property.Value);
				if (String.IsNullOrWhiteSpace(property.Value.GetString()))
				{
					throw InvalidField(manifestFile, "runCommand.fileName", "must contain a non-whitespace character");
				}
			}

			if (fileNameCount != 1)
			{
				throw InvalidField(manifestFile, "runCommand.fileName", "is required exactly once on every launch leaf");
			}
		}

		static void RequireString(FileReference manifestFile, string field, JsonElement value)
		{
			if (value.ValueKind != JsonValueKind.String)
			{
				throw InvalidField(manifestFile, field, "must be a string");
			}
		}

		static FileReference? ResolvePackageFile(string? path, DirectoryReference packageDir)
		{
			if (String.IsNullOrWhiteSpace(path)
				|| path.Contains('\\', StringComparison.Ordinal)
				|| path.StartsWith("/", StringComparison.Ordinal)
				|| Path.IsPathRooted(path)
				|| path.IndexOf(':') >= 0
				|| !path.EndsWith(".msi", StringComparison.Ordinal))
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

			return packageFile;
		}

		static string GetJsonExceptionField(JsonException exception)
		{
			return String.IsNullOrWhiteSpace(exception.Path) ? "manifest" : exception.Path!;
		}

		static InvalidDataException InvalidField(FileReference manifestFile, string field, string reason, Exception? innerException = null)
		{
			string message = $"MSI installer manifest '{manifestFile.FullName}' has invalid field '{field}': {reason}";
			return innerException == null
				? new InvalidDataException(message)
				: new InvalidDataException(message, innerException);
		}
	}
}
