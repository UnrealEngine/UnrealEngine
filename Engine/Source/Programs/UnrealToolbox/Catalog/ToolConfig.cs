// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace UnrealToolbox
{
	/// <summary>
	/// Configuration for a tool that can be shown in the launcher
	/// </summary>
	public class ToolConfig
	{
		/// <summary>
		/// Popup menu item for the tool
		/// </summary>
		public ToolMenuItem? PopupMenu { get; set; }

		/// <summary>
		/// Whether the install/uninstall for this tool needs to be triggered manually
		/// </summary>
		public bool ManualInstall { get; set; }
		
		/// <summary>
		/// Whether the install/uninstall for this tool needs administrator or root privileges
		/// </summary>
		public bool RequiresElevation { get; set; } = false;
		
		/// <summary>
		/// Whether the install/uninstall process window should be hidden
		/// </summary>
		public bool Hidden { get; set; } = false;

		/// <summary>
		/// Relative path to an image displayed for this tool in the catalog UI.
		/// </summary>
		public string? Icon { get; set; }

		/// <summary>
		/// Optional Windows Installer package declaration for this tool.
		/// </summary>
		public ToolInstallerConfig? Installer { get; set; }

		/// <summary>
		/// Optional declaration for reading the version of an externally updated installation.
		/// </summary>
		public ToolInstalledVersionConfig? InstalledVersion { get; set; }

		/// <summary>
		/// Command to run when installing
		/// </summary>
		public ToolCommand? InstallCommand { get; set; }

		/// <summary>
		/// Optional command to run when updating in place
		/// </summary>
		public ToolCommand? UpdateCommand { get; set; }

		/// <summary>
		/// Command to run when uninstalling
		/// </summary>
		public ToolCommand? UninstallCommand { get; set; }

		/// <summary>
		/// Command to run when launching the tool.
		/// Can be a single ToolCommand object or an array of ToolCommand profiles.
		/// </summary>
		[JsonConverter(typeof(ToolCommandOrArrayConverter))]
		public ToolCommand? RunCommand { get; set; }

		/// <summary>
		/// Host-extension requirements related to this tool that Toolbox can surface or manage.
		/// </summary>
		public List<ToolExtensionConfig>? ToolExtensions { get; set; }
	}

	/// <summary>
	/// Declaration of a tool installer package.
	/// </summary>
	public class ToolInstallerConfig
	{
		/// <summary>
		/// Installer type.
		/// </summary>
		public string Type { get; set; } = String.Empty;

		/// <summary>
		/// Relative path to the installer package.
		/// </summary>
		public string Path { get; set; } = String.Empty;

		/// <summary>
		/// Windows Installer product code.
		/// </summary>
		public string ProductCode { get; set; } = String.Empty;
	}

	/// <summary>
	/// Declaration for reading an externally installed tool version.
	/// </summary>
	public class ToolInstalledVersionConfig
	{
		/// <summary>
		/// Absolute path to a Windows executable whose file version represents the installed tool version.
		/// Environment variables are expanded before reading the file.
		/// </summary>
		public string? WindowsFileVersionPath { get; set; }
	}

	/// <summary>
	/// Host-extension requirement related to a tool, such as a packaged extension, plugin, or shell hook.
	/// </summary>
	public class ToolExtensionConfig
	{
		/// <summary>
		/// External host or runtime for this extension.
		/// </summary>
		public string Host { get; set; } = String.Empty;

		/// <summary>
		/// Extension kind within the host.
		/// </summary>
		public string Kind { get; set; } = String.Empty;

		/// <summary>
		/// Stable extension identity within the host and kind.
		/// </summary>
		public string Id { get; set; } = String.Empty;

		/// <summary>
		/// Human-readable extension name.
		/// </summary>
		public string? DisplayName { get; set; }

		/// <summary>
		/// Description displayed in the Tool Extensions view.
		/// </summary>
		public string? Description { get; set; }

		/// <summary>
		/// Relative path to an image displayed for this extension in the Tool Extensions view.
		/// </summary>
		public string? Icon { get; set; }

		/// <summary>
		/// Required, recommended, or optional.
		/// </summary>
		public string Policy { get; set; } = "optional";

		/// <summary>
		/// Toolbox ownership level for this extension.
		/// </summary>
		public string Management { get; set; } = "informational";

		/// <summary>
		/// Expected extension version, if known.
		/// </summary>
		public string? Version { get; set; }

		/// <summary>
		/// Host-specific profile or scope, if applicable.
		/// </summary>
		public string? Profile { get; set; }

		/// <summary>
		/// Host-specific string parameters for configured adapters.
		/// </summary>
		public Dictionary<string, string>? Parameters { get; set; }

		/// <summary>
		/// Relative path to a packaged extension artifact, if applicable.
		/// </summary>
		public string? SourcePath { get; set; }

		/// <summary>
		/// Optional setup guidance URL.
		/// </summary>
		public string? SetupUrl { get; set; }

		/// <summary>
		/// Optional support URL.
		/// </summary>
		public string? SupportUrl { get; set; }
	}

	/// <summary>
	/// Menu item for the tool
	/// </summary>
	public class ToolMenuItem
	{
		/// <summary>
		/// Text to display for the menu item. If null, or a sequence of hyphens, will create a menu separator.
		/// </summary>
		public string? Label { get; set; }

		/// <summary>
		/// Command to run when the menu item is clicked. Will be executed in the root directory of the downloaded tool.
		/// </summary>
		public ToolCommand? Command { get; set; }

		/// <summary>
		/// Child menu items. Cannot be specified at the same time as a tool.
		/// </summary>
		public List<ToolMenuItem>? Children { get; set; }
	}

	/// <summary>
	/// Command to run for a menu item or as a launch profile.
	/// </summary>
	[JsonConverter(typeof(ToolCommandConverter))]
	public class ToolCommand
	{
		/// <summary>
		/// Profile name for display. WorkspaceTool templates may include project-context properties that are expanded for each generated profile.
		/// </summary>
		public string? Name { get; set; }

		/// <summary>
		/// Executable to run. Project-context properties are not supported in this field.
		/// </summary>
		public string FileName { get; set; } = "cmd.exe";

		/// <summary>
		/// Command line arguments for the tool
		/// </summary>
		public List<string>? Arguments { get; set; }

		/// <summary>
		/// Working directory for the process. Fully qualified paths are used as provided. Relative paths resolve from the tool's installation directory. On Windows, rooted paths that are not fully qualified, such as \Config, /Config, or C:Config, are rejected.
		/// WorkspaceTool commands support context property expansion such as $(BranchDir).
		/// If not specified, the process uses the tool's installation directory.
		/// </summary>
		public string? WorkingDirectory { get; set; }

		/// <summary>
		/// Child profiles. When set, this command acts as a container for multiple launch profiles.
		/// Container commands cannot define leaf properties. The default FileName value is ignored for containers.
		/// </summary>
		public List<ToolCommand>? Children { get; set; }

		/// <summary>
		/// Whether Toolbox should generate profiles from discovered project contexts.
		/// Provider properties in the command name, arguments, and working directory are expanded per context.
		/// </summary>
		public bool WorkspaceTool { get; set; }

		/// <summary>
		/// Paths that must exist beneath the project directory for Toolbox to generate a workspace profile.
		/// Every path is required, may identify a file or directory, and uses forward slashes between segments.
		/// </summary>
		public List<string>? RequiredProjectPaths { get; set; }

		/// <summary>
		/// Checks whether a RequiredProjectPaths entry uses the supported project-relative syntax:
		/// non-empty, forward slashes only, not rooted, and no parent directory traversal.
		/// </summary>
		public static bool IsValidRequiredProjectPath(string? path)
		{
			if (String.IsNullOrWhiteSpace(path)
				|| path.Contains('\\', StringComparison.Ordinal)
				|| path.StartsWith('/')
				|| (path.Length >= 2 && Char.IsAsciiLetter(path[0]) && path[1] == ':'))
			{
				return false;
			}
			return !path.Split('/').Any(segment =>
				segment.StartsWith("..", StringComparison.Ordinal)
				&& segment.All(character => character == '.' || character == ' '));
		}

		/// <summary>
		/// Gets the list of profiles for this command. If Children is non-null, returns Children, including an empty list.
		/// Otherwise, returns a list containing just this command.
		/// </summary>
		/// <returns>List of ToolCommand profiles.</returns>
		public IReadOnlyList<ToolCommand> GetProfiles()
		{
			if (Children != null)
			{
				return Children;
			}

			// Single command - return self as the only profile
			return new[] { this };
		}

		/// <summary>
		/// Launches the command as a fire-and-forget process. The given directory is used unless the command defines a working directory.
		/// </summary>
		public void Launch(string workingDir)
		{
			Launch(workingDir, Array.Empty<string>());
		}

		/// <summary>
		/// Launches the command with additional user arguments appended after the tool-defined arguments.
		/// </summary>
		public void Launch(string workingDir, IReadOnlyList<string> additionalArguments)
		{
			Process.Start(CreateStartInfo(workingDir, additionalArguments));
		}

		internal ProcessStartInfo CreateStartInfo(string workingDir, IReadOnlyList<string>? additionalArguments)
		{
			if (Children != null)
			{
				throw new InvalidOperationException("Launch profile containers cannot be launched directly.");
			}
			if (String.IsNullOrEmpty(FileName))
			{
				throw new InvalidOperationException("Tool commands require a non-empty file name.");
			}

			string effectiveWorkingDir = ResolveWorkingDirectory(workingDir, WorkingDirectory);
			string fileName = ResolveExecutablePath(workingDir, effectiveWorkingDir, FileName);

			ProcessStartInfo startInfo = new ProcessStartInfo(fileName);
			if (Arguments != null)
			{
				foreach (string argument in Arguments)
				{
					if (argument == null)
					{
						throw new InvalidOperationException("Tool-defined arguments cannot contain null entries.");
					}
					startInfo.ArgumentList.Add(argument);
				}
			}
			if (additionalArguments != null)
			{
				foreach (string argument in additionalArguments)
				{
					if (argument == null)
					{
						throw new ArgumentException("Additional arguments cannot contain null entries.", nameof(additionalArguments));
					}
					startInfo.ArgumentList.Add(argument);
				}
			}

			startInfo.WorkingDirectory = effectiveWorkingDir;

			return startInfo;
		}

		/// <summary>
		/// Resolves a relative executable from the tool installation directory, then the effective working directory, then the current and persisted Windows PATH entries before leaving it as a bare name for PATH lookup.
		/// </summary>
		public static string ResolveExecutablePath(string workingDir, string effectiveWorkingDir, string fileName)
		{
			string candidate = Path.Combine(workingDir, fileName);
			if (File.Exists(candidate))
			{
				return candidate;
			}

			candidate = Path.Combine(effectiveWorkingDir, fileName);
			if (File.Exists(candidate))
			{
				return candidate;
			}

			if (TryResolvePathExecutable(fileName, out string? pathExecutable))
			{
				return pathExecutable;
			}

			return fileName;
		}

		static bool TryResolvePathExecutable(string fileName, [NotNullWhen(true)] out string? executablePath)
		{
			executablePath = null;
			if (fileName.Contains('\\', StringComparison.Ordinal) || fileName.Contains('/', StringComparison.Ordinal))
			{
				return false;
			}

			List<string?> pathValues = new List<string?>
			{
				Environment.GetEnvironmentVariable("PATH", EnvironmentVariableTarget.Process),
			};
			if (OperatingSystem.IsWindows())
			{
				pathValues.Add(Environment.GetEnvironmentVariable("PATH", EnvironmentVariableTarget.User));
				pathValues.Add(Environment.GetEnvironmentVariable("PATH", EnvironmentVariableTarget.Machine));
			}

			foreach (string? pathValue in pathValues)
			{
				if (String.IsNullOrWhiteSpace(pathValue))
				{
					continue;
				}

				foreach (string rawDirectory in pathValue.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
				{
					string directory = rawDirectory.Trim('"');
					string candidate = Path.Combine(directory, fileName);
					if (File.Exists(candidate))
					{
						executablePath = candidate;
						return true;
					}

					if (OperatingSystem.IsWindows() && String.IsNullOrEmpty(Path.GetExtension(fileName)))
					{
						candidate = $"{candidate}.exe";
						if (File.Exists(candidate))
						{
							executablePath = candidate;
							return true;
						}
					}
				}
			}

			return false;
		}

		/// <summary>
		/// Resolves a command working directory relative to the tool directory and rejects ambiguous rooted paths.
		/// </summary>
		public static string ResolveWorkingDirectory(string workingDir, string? workingDirectory)
		{
			if (String.IsNullOrEmpty(workingDirectory))
			{
				return workingDir;
			}

			if (Path.IsPathFullyQualified(workingDirectory))
			{
				return workingDirectory;
			}

			if (Path.IsPathRooted(workingDirectory))
			{
				throw new ArgumentException("Working directory must be fully qualified or relative to the tool installation directory.", nameof(workingDirectory));
			}

			return Path.Combine(workingDir, workingDirectory);
		}
	}

	/// <summary>
	/// JSON converter for install, uninstall, and menu commands.
	/// </summary>
	public class ToolCommandConverter : JsonConverter<ToolCommand?>
	{
		/// <inheritdoc/>
		public override ToolCommand? Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options)
		{
			if (reader.TokenType == JsonTokenType.Null)
			{
				return null;
			}
			if (reader.TokenType != JsonTokenType.StartObject)
			{
				throw new JsonException($"Unexpected token type {reader.TokenType} when parsing ToolCommand");
			}
			return ToolCommandOrArrayConverter.ReadToolCommand(ref reader, options, allowProfileProperties: false);
		}

		/// <inheritdoc/>
		public override void Write(Utf8JsonWriter writer, ToolCommand? value, JsonSerializerOptions options)
		{
			if (value == null)
			{
				writer.WriteNullValue();
				return;
			}
			ToolCommandOrArrayConverter.WriteToolCommand(writer, value, options, allowProfileProperties: false);
		}
	}
}
