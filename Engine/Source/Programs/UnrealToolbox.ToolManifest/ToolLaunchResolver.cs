// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Text;
using System.Text.Json;

namespace UnrealToolbox
{
	/// <summary>A command from the durable active deployment.</summary>
	public sealed record ToolLaunchResolution(string ToolId, string LauncherId, string DeploymentId, string Directory, ToolLauncher Launcher)
	{
		/// <summary>Builds a direct child launch without allocating or redirecting a console.</summary>
		public ProcessStartInfo CreateStartInfo(string callerDirectory, IReadOnlyList<string> arguments, string? rawArguments = null)
		{
			ToolCommand command = Launcher.Command;
			if (command.Children != null || command.LaunchHelper != null)
			{
				throw new InvalidDataException("A stable launcher requires a direct command.");
			}
			string workingDirectory = command.WorkingDirectory == null
				? Path.GetFullPath(callerDirectory)
				: ToolCommand.ResolveWorkingDirectory(Directory, command.WorkingDirectory);
			if (!System.IO.Directory.Exists(workingDirectory))
			{
				throw new DirectoryNotFoundException("The launch working directory does not exist.");
			}
			ProcessStartInfo startInfo = new ProcessStartInfo(ToolCommand.ResolveExecutablePath(Directory, workingDirectory, command.FileName))
			{
				UseShellExecute = false,
				WorkingDirectory = workingDirectory,
			};
			IEnumerable<string> fixedArguments = command.Arguments ?? Enumerable.Empty<string>();
			// Toolbox runs a Windows Installer package only from a manifest's installer declaration, after checking its hash, so msiexec started
			// here may only uninstall a product by its product code. Only msiexec started directly is recognized. A wrapper such as cmd /c msiexec
			// runs as the manifest author wrote it. Raw arguments count as one token, so anything but a plain uninstall is refused. They reach msiexec
			// unquoted, so whitespace in them is refused too. msiexec would split them into more arguments than the check saw.
			IEnumerable<string> finalArguments = fixedArguments.Concat(!String.IsNullOrEmpty(rawArguments) ? new[] { rawArguments } : arguments);
			bool startsMsiexec = ToolCommand.IsWindowsInstallerExecutable(command.FileName) || ToolCommand.IsWindowsInstallerExecutable(startInfo.FileName);
			if (startsMsiexec && (!ToolCommand.IsProductCodeUninstall(finalArguments) || rawArguments?.Any(Char.IsWhiteSpace) == true))
			{
				throw new InvalidDataException("This launcher starts Windows Installer (msiexec) for more than removing a product by its product code, so Toolbox did not start it. Toolbox runs an installer package only from a tool manifest's installer declaration, after checking its hash.");
			}
			if (rawArguments != null)
			{
				if (!OperatingSystem.IsWindows())
				{
					throw new PlatformNotSupportedException("Raw Windows arguments require Windows.");
				}
				if (arguments.Count != 0 || rawArguments.Contains('\0', StringComparison.Ordinal))
				{
					throw new ArgumentException("Raw arguments cannot be combined with argv or contain a null character.");
				}
				startInfo.Arguments = String.Join(" ", fixedArguments.Select(QuoteWindowsArgument));
				if (rawArguments.Length != 0)
				{
					startInfo.Arguments += (startInfo.Arguments.Length == 0 ? "" : " ") + rawArguments;
				}
			}
			else
			{
				foreach (string argument in fixedArguments.Concat(arguments))
				{
					ArgumentNullException.ThrowIfNull(argument);
					startInfo.ArgumentList.Add(argument);
				}
			}
			return startInfo;
		}

		static string QuoteWindowsArgument(string argument)
		{
			ArgumentNullException.ThrowIfNull(argument);
			StringBuilder result = new StringBuilder("\"");
			int backslashes = 0;
			foreach (char character in argument)
			{
				if (character == '\\')
				{
					backslashes++;
					continue;
				}
				result.Append('\\', character == '"' ? backslashes * 2 + 1 : backslashes);
				result.Append(character);
				backslashes = 0;
			}
			result.Append('\\', backslashes * 2);
			return result.Append('"').ToString();
		}
	}

	/// <summary>Reads Current from the primary Toolbox catalog without maintaining another selection.</summary>
	public static class ToolLaunchResolver
	{
		/// <summary>Resolves using the catalog location registered by Prepare.</summary>
		public static ToolLaunchResolution Resolve(string dataDir, string toolId, string launcherId)
		{
			(string catalogFile, string toolsRoot) = ManagedToolLaunchRegistration.GetCatalogLocation(dataDir, toolId);
			return Resolve(catalogFile, toolsRoot, toolId, launcherId);
		}

		/// <summary>Resolves a durable catalog snapshot. Callers that launch must hold a read lease.</summary>
		public static ToolLaunchResolution Resolve(string catalogFile, string defaultToolsRoot, string toolId, string launcherId)
		{
			ToolLaunchPaths.ValidateIdentifier(toolId, nameof(toolId));
			ToolLaunchPaths.ValidateIdentifier(launcherId, nameof(launcherId));
			using FileStream stream = new FileStream(catalogFile, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete);
			using JsonDocument document = JsonDocument.Parse(stream, new JsonDocumentOptions { AllowTrailingCommas = true, CommentHandling = JsonCommentHandling.Skip });
			JsonElement items = GetProperty(document.RootElement, "items");
			if (items.ValueKind != JsonValueKind.Array)
			{
				throw new InvalidDataException("The Toolbox catalog has no tool list.");
			}
			JsonElement[] matches = items.EnumerateArray().Where(item => GetProperty(item, "id").GetString() == toolId).ToArray();
			if (matches.Length != 1)
			{
				throw new InvalidDataException("The Toolbox catalog does not contain one installed record for this tool.");
			}
			JsonElement item = matches[0];
			if (GetProperty(item, "toolOwned").ValueKind is not (JsonValueKind.Undefined or JsonValueKind.Null))
			{
				throw new InvalidDataException("A tool-owned installation has no Toolbox-managed launch deployment.");
			}
			JsonElement current = GetProperty(item, "current");
			if (current.ValueKind != JsonValueKind.Object)
			{
				throw new InvalidDataException("The tool has no committed current deployment.");
			}
			string deploymentId = GetProperty(current, "id").GetString() ?? throw new InvalidDataException("Current has no deployment id.");
			if (deploymentId.Length != 24 || deploymentId.Any(character => !Char.IsAsciiHexDigitLower(character)))
			{
				throw new InvalidDataException("Current has an invalid deployment id.");
			}
			JsonElement managedRoot = GetProperty(item, "managedToolsRoot");
			string toolsRoot = managedRoot.ValueKind == JsonValueKind.String ? managedRoot.GetString() ?? defaultToolsRoot : defaultToolsRoot;
			if (!Path.IsPathFullyQualified(toolsRoot))
			{
				throw new InvalidDataException("The managed tools root is not fully qualified.");
			}
			string directory = Path.Combine(Path.GetFullPath(toolsRoot), toolId, deploymentId);
			ToolLaunchPaths.ValidateExistingPath(directory);
			string marker = Path.Combine(Path.GetDirectoryName(directory)!, ".unrealtoolbox-owned");
			ToolLaunchPaths.ValidateExistingPath(marker);
			if (!File.ReadAllBytes(marker).AsSpan().SequenceEqual(Encoding.UTF8.GetBytes(toolId)))
			{
				throw new InvalidDataException("The installed tool folder is not owned by this tool.");
			}
			string manifestFile = Path.Combine(directory, "Toolbox.json");
			ToolLaunchPaths.ValidateExistingPath(manifestFile);
			ToolConfig config = JsonSerializer.Deserialize<ToolConfig>(File.ReadAllBytes(manifestFile), ToolManifestJson.RuntimeDeserializerOptions)
				?? throw new InvalidDataException("The current deployment has no manifest.");
			ToolManifestValidationIssue? error = ToolManifestValidator.Validate(config, null).Issues.FirstOrDefault(issue => issue.Severity == ToolManifestValidationSeverity.Error);
			if (error != null)
			{
				throw new InvalidDataException($"The current tool manifest is invalid at {error.Path}: {error.Message}");
			}
			if (config.Launchers == null || !config.Launchers.TryGetValue(launcherId, out ToolLauncher? launcher) || launcher == null)
			{
				throw new InvalidDataException("The current deployment does not declare this launcher.");
			}
			return new ToolLaunchResolution(toolId, launcherId, deploymentId, directory, launcher);
		}

		static JsonElement GetProperty(JsonElement element, string name)
		{
			JsonElement result = default;
			if (element.ValueKind != JsonValueKind.Object)
			{
				return result;
			}
			bool found = false;
			foreach (JsonProperty property in element.EnumerateObject())
			{
				if (String.Equals(property.Name, name, StringComparison.OrdinalIgnoreCase))
				{
					if (found)
					{
						throw new InvalidDataException("The Toolbox catalog contains duplicate properties.");
					}
					result = property.Value;
					found = true;
				}
			}
			return result;
		}
	}

	internal static class ToolLaunchPaths
	{
		const string ReservedDevicePattern = @"(?:[Cc][Oo][Nn](?:[Ii][Nn]\$|[Oo][Uu][Tt]\$)?|[Pp][Rr][Nn]|[Aa][Uu][Xx]|[Nn][Uu][Ll]|(?:[Cc][Oo][Mm]|[Ll][Pp][Tt])[1-9\u00B9\u00B2\u00B3])";
		const string WhitespacePattern = @"\u0009-\u000D\u0020\u0085\u00A0\u1680\u2000-\u200A\u2028\u2029\u202F\u205F\u3000";
		internal const string IdentifierPattern = @"^(?!" + ReservedDevicePattern + @"(?:[.]|(?![\s\S])))[A-Za-z0-9_-](?:[A-Za-z0-9_.-]*[A-Za-z0-9_-])?(?![\s\S])";
		internal const string ShortcutNamePattern = @"^(?!" + ReservedDevicePattern + @"[ .]*(?:[.]|(?![\s\S])))(?![" + WhitespacePattern + @"])[^\u0000-\u001F<>:""/\\|?*]*[^\u0000-\u001F<>:""/\\|?*." + WhitespacePattern + @"](?![\s\S])";

		internal static string GetToolDirectory(string dataDir, string toolId)
		{
			ValidateIdentifier(toolId, nameof(toolId));
			if (!Path.IsPathFullyQualified(dataDir))
			{
				throw new ArgumentException("The Toolbox data directory must be fully qualified.", nameof(dataDir));
			}
			return Path.Combine(Path.GetFullPath(dataDir), "Launchers", toolId);
		}

		internal static bool IsIdentifier(string? value)
			=> !String.IsNullOrEmpty(value) && value.Length <= 64 && value[0] != '.' && value[^1] != '.'
				&& value.All(character => Char.IsAsciiLetterOrDigit(character) || character is '-' or '_' or '.')
				&& !IsDeviceName(value);

		internal static void ValidateIdentifier(string value, string name)
		{
			if (!IsIdentifier(value))
			{
				throw new ArgumentException("Use a portable identifier of at most 64 ASCII letters, digits, hyphens, underscores or periods.", name);
			}
		}

		internal static bool IsShortcutName(string value)
			=> !String.IsNullOrWhiteSpace(value) && value.Length <= 251 && value == value.Trim() && value[^1] != '.'
				&& !value.Any(character => character < ' ' || "<>:\"/\\|?*".Contains(character, StringComparison.Ordinal))
				&& !IsDeviceName(value);

		internal static bool IsDeviceName(string value)
		{
			string name = value.Split('.')[0].TrimEnd(' ');
			return name.Equals("CON", StringComparison.OrdinalIgnoreCase) || name.Equals("PRN", StringComparison.OrdinalIgnoreCase)
				|| name.Equals("AUX", StringComparison.OrdinalIgnoreCase) || name.Equals("NUL", StringComparison.OrdinalIgnoreCase)
				|| name.Equals("CONIN$", StringComparison.OrdinalIgnoreCase) || name.Equals("CONOUT$", StringComparison.OrdinalIgnoreCase)
				|| (name.Length == 4 && (name.StartsWith("COM", StringComparison.OrdinalIgnoreCase) || name.StartsWith("LPT", StringComparison.OrdinalIgnoreCase)) && name[3] is (>= '1' and <= '9') or '\u00b9' or '\u00b2' or '\u00b3');
		}

		internal static void ValidateExistingPath(string path)
		{
			string? candidate = Path.GetFullPath(path);
			while (candidate != null)
			{
				if ((File.GetAttributes(candidate) & FileAttributes.ReparsePoint) != 0)
				{
					throw new InvalidDataException("The tool launch path contains a link.");
				}
				candidate = Path.GetDirectoryName(candidate);
			}
		}
	}
}
