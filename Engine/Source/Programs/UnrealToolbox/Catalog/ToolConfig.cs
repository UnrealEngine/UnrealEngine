// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Globalization;
using System.Runtime.Versioning;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;
using Microsoft.Win32;

namespace UnrealToolbox
{
	internal delegate string? PathEnvironmentReader(EnvironmentVariableTarget target);
	internal delegate (string Value, RegistryValueKind Kind)? AppPathValueReader(RegistryHive hive, RegistryView view, string key);

	/// <summary>
	/// Configuration for a tool that can be shown in the launcher
	/// </summary>
	public class ToolConfig
	{
		/// <summary>
		/// Lifecycle authority. Omission retains Toolbox-managed installation.
		/// </summary>
		public string? LifecycleOwner { get; set; }

		/// <summary>
		/// External application identity and owner handoff destinations for a tool-owned descriptor.
		/// </summary>
		public ToolExternalInstallationConfig? ExternalInstallation { get; set; }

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
		/// Whether the install/uninstall process window should be hidden. MSI operations also suppress native UI.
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
		/// Optional archive finalization command, run after stable launchers and Current are durable.
		/// Failure retains the activated deployment for an explicit retry.
		/// </summary>
		public ToolCommand? PostInstallCommand { get; set; }

		/// <summary>
		/// Stable launcher declarations keyed by an immutable launcher identifier.
		/// </summary>
		public Dictionary<string, ToolLauncher>? Launchers { get; set; }

		/// <summary>
		/// Command to run when uninstalling
		/// </summary>
		public ToolCommand? UninstallCommand { get; set; }

		/// <summary>Optional direct command or helper that requests graceful application closure.</summary>
		public ToolCommand? CloseCommand { get; set; }

		/// <summary>Optional MCP close action. Declare either closeCommand or closeMcp.</summary>
		public ToolMcpCloseCommand? CloseMcp { get; set; }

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
	/// An installed command exposed through Toolbox-owned stable launch registrations.
	/// </summary>
	public sealed class ToolLauncher
	{
		/// <summary>Command resolved from the authoritative current deployment.</summary>
		[JsonRequired]
		public ToolCommand Command { get; set; } = new ToolCommand();

		/// <summary>Optional command name exposed in the Toolbox user command directory.</summary>
		public string? CommandAlias { get; set; }

		/// <summary>Optional shortcut name beneath Programs/Unreal Toolbox.</summary>
		public string? StartMenuName { get; set; }

		/// <summary>Whether this launcher may be enabled at sign-in. Updates never enable it.</summary>
		public bool Startup { get; set; }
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

		/// <summary>
		/// Windows Installer upgrade code.
		/// </summary>
		public string? UpgradeCode { get; set; }

		/// <summary>
		/// Optional contained executable that owns resumable installation of this MSI.
		/// </summary>
		public string? InstallHandoff { get; set; }

		/// <summary>Uses native MSI servicing for registered products and probes for migration on first install.</summary>
		[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
		public bool InstallHandoffProbe { get; set; }

		/// <summary>Allows native MSI Repair when the install handoff is not required for maintenance.</summary>
		[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
		public bool NativeRepair { get; set; }

		/// <summary>Requires Toolbox to own the complete per-user native MSI operation and application admission.</summary>
		[JsonIgnore(Condition = JsonIgnoreCondition.WhenWritingDefault)]
		public bool RequiresToolbox { get; set; }
	}

	/// <summary>
	/// Declaration for reading an externally installed tool version.
	/// </summary>
	public class ToolInstalledVersionConfig
	{
		/// <summary>
		/// Absolute path or bare executable name whose Windows file version represents the installed tool version.
		/// Bare executable names are resolved from the tool deployment directory, Windows PATH, and machine App Paths entries.
		/// Environment variables are expanded before reading the file.
		/// </summary>
		public string? WindowsFileVersionPath { get; set; }

		/// <summary>
		/// Absolute or environment-expanded path, or bare executable name, whose Windows product version represents the installed tool version.
		/// The +build metadata suffix is ignored. Prerelease labels are preserved.
		/// Bare names use the same resolution as WindowsFileVersionPath.
		/// </summary>
		public string? WindowsProductVersionPath { get; set; }

		/// <summary>
		/// Whether the Windows Installer ProductVersion represents the installed tool version.
		/// </summary>
		public bool? WindowsMsiProductVersion { get; set; }

		/// <summary>
		/// Registry declaration for reading an Add or Remove Programs display version.
		/// </summary>
		public WindowsArpDisplayVersionConfig? WindowsArpDisplayVersion { get; set; }
	}

	/// <summary>
	/// Registry location for reading an Add or Remove Programs display version.
	/// </summary>
	public sealed class WindowsArpDisplayVersionConfig
	{
		/// <summary>
		/// Registry hive.
		/// </summary>
		public string Hive { get; set; } = String.Empty;

		/// <summary>
		/// Registry view.
		/// </summary>
		public string View { get; set; } = String.Empty;

		/// <summary>
		/// Registry key.
		/// </summary>
		public string Key { get; set; } = String.Empty;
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
		/// If not specified, direct launches use the tool's installation directory. Terminal launches prefer the per-launch selected directory, then a remembered profile directory, then the user profile. Invalid directories do not fall back.
		/// </summary>
		public string? WorkingDirectory { get; set; }

		/// <summary>
		/// Optional launch participant. "terminal" requests platform-neutral interactive terminal assistance.
		/// The current backend supports native Windows commands only. The helper identifier is not an OS selector.
		/// Omission preserves existing launch behavior. Only runCommand leaves support this field.
		/// </summary>
		public string? LaunchHelper { get; set; }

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
		/// Gets the command that generates workspace profiles: this command, or the one profile that sets WorkspaceTool. A container is never the template.
		/// </summary>
		public ToolCommand? GetWorkspaceTemplate()
			=> Children != null ? Children.FirstOrDefault(profile => profile.WorkspaceTool) : WorkspaceTool ? this : null;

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

		/// <summary>Resolves a direct command and its arguments from the tool installation directory.</summary>
		public ProcessStartInfo CreateStartInfo(string workingDir, IReadOnlyList<string>? additionalArguments)
		{
			if (LaunchHelper != null)
			{
				throw new InvalidOperationException("Commands declaring launchHelper must be launched through Toolbox's helper path.");
			}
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
		/// Resolves a relative executable from the tool installation directory, effective working directory, current and persisted Windows PATH entries, then machine App Paths before leaving it as a bare name for PATH lookup.
		/// </summary>
		public static string ResolveExecutablePath(string workingDir, string effectiveWorkingDir, string fileName)
			=> ResolveExistingExecutable(workingDir, effectiveWorkingDir, fileName) ?? fileName;

		/// <summary>
		/// Whether a file name or resolved path names Windows Installer (msiexec), with either path separator, surrounding quotes and any case.
		/// Only msiexec started directly is recognized. A wrapper such as cmd /c msiexec is the tool author's responsibility.
		/// </summary>
		public static bool IsWindowsInstallerExecutable(string? path)
		{
			if (String.IsNullOrWhiteSpace(path))
			{
				return false;
			}
			// Windows ignores trailing periods and spaces in file names.
			string name = path.Trim().Trim('"', '\'').Split('/', '\\')[^1].TrimEnd('.', ' ');
			return String.Equals(name, "msiexec", StringComparison.OrdinalIgnoreCase) || String.Equals(name, "msiexec.exe", StringComparison.OrdinalIgnoreCase);
		}

		/// <summary>
		/// Whether msiexec started directly does anything other than uninstall a product by its braced product code. Outside MCP, that uninstall
		/// is the only msiexec form Toolbox starts from a command, because a package must use the manifest's installer declaration, which Toolbox
		/// verifies first. Only msiexec started directly is recognized, so a wrapper such as cmd /c msiexec is not checked.
		/// </summary>
		public static bool RunsWindowsInstallerPackage(string? fileName, IEnumerable<string?>? arguments)
			=> IsWindowsInstallerExecutable(fileName) && !IsProductCodeUninstall(arguments, out _);

		/// <summary>
		/// Whether msiexec arguments only uninstall a product by its braced product code. See the overload that reports the first argument that breaks the rule.
		/// </summary>
		public static bool IsProductCodeUninstall(IEnumerable<string?>? arguments)
			=> IsProductCodeUninstall(arguments, out _);

		/// <summary>
		/// Whether msiexec arguments only uninstall a product by its braced product code: exactly one /x or /uninstall followed by the code, either as
		/// the next argument or joined to the option, plus optional quiet, restart and logging options and a few properties that only affect how the
		/// uninstall runs. Each argument is one msiexec token. .NET quotes arguments with C runtime rules and msiexec parses the command line again,
		/// so a quote or space inside an argument could split it into another option. Quotes are refused everywhere, and spaces everywhere except in
		/// the log file path.
		/// </summary>
		/// <param name="arguments">The expanded arguments, as Toolbox passes them.</param>
		/// <param name="disallowedArgument">The first argument that breaks the rule, or null when none does but no uninstall by product code was given.</param>
		public static bool IsProductCodeUninstall(IEnumerable<string?>? arguments, out string? disallowedArgument)
		{
			string?[] tokens = (arguments ?? Enumerable.Empty<string?>()).ToArray();
			bool uninstall = false;
			for (int index = 0; index < tokens.Length; index++)
			{
				string? token = tokens[index];
				if (!IsPlainMsiexecToken(token) || NamesWindowsInstallerPackage(token))
				{
					disallowedArgument = token ?? String.Empty;
					return false;
				}
				if (token[0] is '/' or '-')
				{
					string option = token[1..].ToUpperInvariant();
					if (option.Length == 0)
					{
						disallowedArgument = token;
						return false;
					}
					bool separateCode = option is "X" or "UNINSTALL";
					string? productCode = separateCode ? (index + 1 < tokens.Length ? tokens[++index] : null)
						: option.StartsWith('X') ? token[2..]
						: option.StartsWith("UNINSTALL", StringComparison.Ordinal) ? token[10..]
						: null;
					if (separateCode || productCode != null)
					{
						// Exactly one uninstall, by a braced product code. msiexec reads an unbraced value as a package path.
						if (uninstall || !IsPlainMsiexecToken(productCode) || !Guid.TryParseExact(productCode, "B", out _))
						{
							disallowedArgument = uninstall || productCode == null ? token : productCode;
							return false;
						}
						uninstall = true;
						continue;
					}
					if (IsQuietOrRestartOption(option))
					{
						continue;
					}
					if (option == "LOG" || (option[0] == 'L' && option.Skip(1).All(flag => "IWEAROUMCPVX+!*".Contains(flag, StringComparison.Ordinal))))
					{
						// The log file path may contain spaces, but not quotes or control characters, and it cannot be an option or a package.
						string? logFile = index + 1 < tokens.Length ? tokens[++index] : null;
						if (String.IsNullOrEmpty(logFile) || logFile[0] is '/' or '-' || logFile.Any(character => character == '"' || Char.IsControl(character))
							|| NamesWindowsInstallerPackage(logFile))
						{
							disallowedArgument = logFile ?? token;
							return false;
						}
						continue;
					}
					// Repair and reinstall by product code are refused too. They can read from the product's source list rather than the cached package.
					disallowedArgument = token;
					return false;
				}
				int equals = token.IndexOf('=', StringComparison.Ordinal);
				string name = equals < 0 ? String.Empty : token[..equals];
				// Values are plain words, numbers and comma-separated feature lists, so a value cannot carry a path or an option such as /iC:\p.bin.
				if (!s_allowedUninstallProperties.Contains(name) || !Char.IsAsciiLetter(name[0]) || !name.All(character => Char.IsAsciiLetterOrDigit(character) || character is '_' or '.')
					|| !token[(equals + 1)..].All(character => Char.IsAsciiLetterOrDigit(character) || character is '_' or '.' or ','))
				{
					disallowedArgument = token;
					return false;
				}
			}
			disallowedArgument = null;
			return uninstall;
		}

		/// <summary>
		/// Describes why the msiexec rule refused a command, for the user, naming the argument that broke it. The argument comes from a manifest and
		/// can name a user path. The text reaches the Toolbox UI, the local log, and MCP clients through the pending message, never telemetry or
		/// Sentry. Agents already see manifest-controlled descriptions, so the argument is shown there too, but it is cleaned and cut to a bounded
		/// length first (see <see cref="SanitizeRefusedArgument"/>).
		/// </summary>
		public static string DescribeWindowsInstallerRefusal(string? disallowedArgument)
			=> disallowedArgument != null
				? $"uses '{SanitizeRefusedArgument(disallowedArgument)}', which Toolbox doesn't allow with msiexec"
				: "starts msiexec without removing a product by its braced product code";

		const int MaxRefusedArgumentLength = 80;

		/// <summary>
		/// Cleans an argument from a manifest before it is shown or logged. Control and format characters (line breaks, tabs, bidirectional overrides)
		/// and line or paragraph separators become spaces, so the argument cannot add lines to, or reorder, a dialog, log or message. Text longer than
		/// <paramref name="maxLength"/> UTF-16 characters is cut and ends with an ellipsis. The cut falls between whole characters, because JSON
		/// writers reject half a surrogate pair and the pending message is serialized for MCP clients.
		/// </summary>
		public static string SanitizeRefusedArgument(string argument, int maxLength = MaxRefusedArgumentLength)
		{
			StringBuilder text = new StringBuilder();
			foreach (Rune rune in argument.EnumerateRunes())
			{
				if (text.Length + rune.Utf16SequenceLength > maxLength)
				{
					return text.Append('\u2026').ToString();
				}
				text.Append(Rune.GetUnicodeCategory(rune) is UnicodeCategory.Control or UnicodeCategory.Format or UnicodeCategory.LineSeparator or UnicodeCategory.ParagraphSeparator
					? " " : rune.ToString());
			}
			return text.ToString();
		}

		// Only properties that change how the uninstall restarts, prompts or which features it removes. Every other property is refused, because
		// some apply transforms or patches, change the product's source list, or turn the uninstall into an install, repair or advertisement.
		static readonly HashSet<string> s_allowedUninstallProperties = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
		{
			"REBOOT", "REBOOTPROMPT", "MSIRESTARTMANAGERCONTROL", "MSIDISABLERMRESTART", "MSIRMSHUTDOWN", "ALLUSERS", "REMOVE",
		};

		// An option, product code or property is a single token with no quotes or whitespace, so msiexec cannot split it into more tokens.
		static bool IsPlainMsiexecToken([NotNullWhen(true)] string? token)
			=> !String.IsNullOrEmpty(token) && !token.Any(character => character == '"' || Char.IsWhiteSpace(character) || Char.IsControl(character));

		static bool IsQuietOrRestartOption(string option)
		{
			if (option is "QUIET" or "PASSIVE" or "NORESTART" or "FORCERESTART" or "PROMPTRESTART")
			{
				return true;
			}
			if (option[0] != 'Q')
			{
				return false;
			}
			// /q with an optional UI level and + or -. Only the basic UI can also hide its cancel button with !.
			string level = option[1..];
			if (level.StartsWith('B') && level.EndsWith('!'))
			{
				level = level[..^1];
			}
			if (level.EndsWith('+') || level.EndsWith('-'))
			{
				level = level[..^1];
			}
			return level is "" or "N" or "B" or "R" or "F";
		}

		// Windows ignores trailing periods and spaces in file names.
		static bool NamesWindowsInstallerPackage(string value)
		{
			string name = value.TrimEnd('.', ' ');
			return name.EndsWith(".msi", StringComparison.OrdinalIgnoreCase) || name.EndsWith(".msp", StringComparison.OrdinalIgnoreCase) || name.EndsWith(".mst", StringComparison.OrdinalIgnoreCase);
		}

		internal static string ResolveExecutablePath(string workingDir, string effectiveWorkingDir, string fileName, PathEnvironmentReader pathEnvironmentReader, AppPathValueReader appPathValueReader)
			=> ResolveExistingExecutable(workingDir, effectiveWorkingDir, fileName, pathEnvironmentReader, appPathValueReader) ?? fileName;

		/// <summary>
		/// Resolves an existing executable from the deployment, launch working directory, PATH, and Windows App Paths locations.
		/// </summary>
		public static string? ResolveExistingExecutable(string deploymentDirectory, string? launchWorkingDirectory, string fileName)
			=> ResolveExistingExecutable(deploymentDirectory, launchWorkingDirectory, new[] { fileName });

		/// <summary>
		/// Searches ordered executable candidates within each deployment, working directory, and PATH location.
		/// </summary>
		public static string? ResolveExistingExecutable(string deploymentDirectory, string? launchWorkingDirectory, IReadOnlyList<string> fileNames)
		{
			PathEnvironmentReader pathEnvironmentReader = target => Environment.GetEnvironmentVariable("PATH", target);
			if (OperatingSystem.IsWindows())
			{
				return ResolveExistingExecutable(deploymentDirectory, launchWorkingDirectory, fileNames, pathEnvironmentReader, ReadAppPathValue);
			}
			return ResolveExistingExecutable(deploymentDirectory, launchWorkingDirectory, fileNames, pathEnvironmentReader, static (_, _, _) => null);
		}

		internal static string? ResolveExistingExecutable(string deploymentDirectory, string? launchWorkingDirectory, string fileName, PathEnvironmentReader pathEnvironmentReader, AppPathValueReader appPathValueReader)
			=> ResolveExistingExecutable(deploymentDirectory, launchWorkingDirectory, new[] { fileName }, pathEnvironmentReader, appPathValueReader);

		internal static string? ResolveExistingExecutable(string deploymentDirectory, string? launchWorkingDirectory, IReadOnlyList<string> fileNames, PathEnvironmentReader pathEnvironmentReader, AppPathValueReader appPathValueReader)
		{
			string[] executableNames = fileNames.SelectMany(GetExecutableNames).ToArray();
			if (TryResolveDirectoryExecutable(deploymentDirectory, executableNames, out string? executable))
			{
				return executable;
			}
			if (launchWorkingDirectory != null && TryResolveDirectoryExecutable(launchWorkingDirectory, executableNames, out executable))
			{
				return executable;
			}
			if (TryResolvePathExecutable(executableNames, pathEnvironmentReader, out executable))
			{
				return executable;
			}
			if (OperatingSystem.IsWindows() && TryResolveAppPathExecutable(executableNames, appPathValueReader, out executable))
			{
				return executable;
			}
			return null;
		}

		static bool TryResolveDirectoryExecutable(string directory, IReadOnlyList<string> executableNames, [NotNullWhen(true)] out string? executablePath)
		{
			foreach (string executableName in executableNames)
			{
				string candidate = Path.IsPathFullyQualified(executableName) ? executableName : Path.Combine(directory, executableName);
				if (Path.IsPathFullyQualified(candidate) && File.Exists(candidate))
				{
					executablePath = candidate;
					return true;
				}
			}
			executablePath = null;
			return false;
		}

		static bool TryResolvePathExecutable(IReadOnlyList<string> executableNames, PathEnvironmentReader pathEnvironmentReader, [NotNullWhen(true)] out string? executablePath)
		{
			executablePath = null;
			if (executableNames.Any(name => name.Contains('\\', StringComparison.Ordinal) || name.Contains('/', StringComparison.Ordinal)))
			{
				return false;
			}

			foreach (string directory in GetPathDirectories(target => pathEnvironmentReader(target), OperatingSystem.IsWindows()))
			{
				if (TryResolveDirectoryExecutable(directory, executableNames, out executablePath))
				{
					return true;
				}
			}
			return false;
		}

		/// <summary>Enumerates process PATH directories, followed by Windows User and Machine PATH directories when requested.</summary>
		public static IEnumerable<string> GetPathDirectories(Func<EnvironmentVariableTarget, string?> pathEnvironmentReader, bool includePersistedWindowsPath)
		{
			List<EnvironmentVariableTarget> targets = new List<EnvironmentVariableTarget> { EnvironmentVariableTarget.Process };
			if (includePersistedWindowsPath)
			{
				targets.Add(EnvironmentVariableTarget.User);
				targets.Add(EnvironmentVariableTarget.Machine);
			}

			foreach (EnvironmentVariableTarget target in targets)
			{
				string? pathValue = pathEnvironmentReader(target);
				if (String.IsNullOrWhiteSpace(pathValue))
				{
					continue;
				}

				foreach (string rawDirectory in pathValue.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries))
				{
					yield return rawDirectory.Trim('"');
				}
			}
		}

		[SupportedOSPlatform("windows")]
		static bool TryResolveAppPathExecutable(IReadOnlyList<string> executableNames, AppPathValueReader appPathValueReader, [NotNullWhen(true)] out string? executablePath)
		{
			executablePath = null;
			if (executableNames.Any(name => name.Contains('\\', StringComparison.Ordinal) || name.Contains('/', StringComparison.Ordinal)))
			{
				return false;
			}

			foreach (string executableName in executableNames)
			{
				foreach ((RegistryHive hive, RegistryView view) in new[]
				{
					(RegistryHive.LocalMachine, RegistryView.Registry64),
					(RegistryHive.LocalMachine, RegistryView.Registry32),
				})
				{
					(string Value, RegistryValueKind Kind)? value = appPathValueReader(hive, view, executableName);
					if (!value.HasValue)
					{
						continue;
					}
					(string Value, RegistryValueKind Kind) registryValue = value.Value;
					if (registryValue.Kind != RegistryValueKind.String && registryValue.Kind != RegistryValueKind.ExpandString)
					{
						continue;
					}

					string candidate = registryValue.Kind == RegistryValueKind.ExpandString ? Environment.ExpandEnvironmentVariables(registryValue.Value) : registryValue.Value;
					if (candidate.Length >= 2 && candidate[0] == '"' && candidate[^1] == '"')
					{
						candidate = candidate[1..^1];
					}
					if (Path.IsPathFullyQualified(candidate) && File.Exists(candidate))
					{
						executablePath = candidate;
						return true;
					}
				}
			}
			return false;
		}

		static IEnumerable<string> GetExecutableNames(string fileName)
		{
			if (OperatingSystem.IsWindows() && String.IsNullOrEmpty(Path.GetExtension(fileName)))
			{
				yield return $"{fileName}.exe";
			}
			yield return fileName;
		}

		[SupportedOSPlatform("windows")]
		static (string Value, RegistryValueKind Kind)? ReadAppPathValue(RegistryHive hive, RegistryView view, string key)
		{
			try
			{
				using RegistryKey baseKey = RegistryKey.OpenBaseKey(hive, view);
				using RegistryKey? appPathKey = baseKey.OpenSubKey($@"Software\Microsoft\Windows\CurrentVersion\App Paths\{key}");
				if (appPathKey == null)
				{
					return null;
				}

				object? value = appPathKey.GetValue(null, null, RegistryValueOptions.DoNotExpandEnvironmentNames);
				return value is string stringValue ? (stringValue, appPathKey.GetValueKind(null)) : null;
			}
			catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException || ex is ArgumentException || ex is System.Security.SecurityException)
			{
				return null;
			}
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
