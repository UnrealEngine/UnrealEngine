// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using System.Text.RegularExpressions;

namespace UnrealToolbox
{
	/// <summary>
	/// Validates Toolbox manifest declarations.
	/// </summary>
	public static class ToolManifestValidator
	{
		/// <summary>
		/// Validates a manifest.
		/// </summary>
		public static ToolManifestValidationResult Validate(ToolConfig config, DirectoryReference? packageDir, string? marketplaceVersion = null)
			=> ValidateCore(config, packageDir, marketplaceVersion, allowToolOwned: false);

		/// <summary>
		/// Validates a versioned tool-owned integration without adopting installation ownership.
		/// </summary>
		public static ToolManifestValidationResult ValidateToolOwnedDescriptor(ToolOwnedToolDescriptor descriptor)
		{
			ToolManifestValidationResult result = ValidateCore(descriptor, null, null, allowToolOwned: true);
			if (descriptor.ContractVersion is not (1 or 2))
			{
				result.AddError("contractVersion", "Unsupported tool-owned descriptor contract version. Expected 1 or 2.");
			}
			ValidateRequired(descriptor.Id, "id", result);
			if (!String.IsNullOrEmpty(descriptor.Id) && (descriptor.Id.Length > 64 || descriptor.Id[0] == '.' || descriptor.Id[^1] == '.'
				|| descriptor.Id.Any(character => !Char.IsAsciiLetterOrDigit(character) && character is not ('-' or '_' or '.'))))
			{
				result.AddError("id", "Use a ToolId of at most 64 ASCII letters, digits, hyphens, underscores, or periods. A period cannot start or end the ID.");
			}
			ValidateRequired(descriptor.Revision, "revision", result);
			ValidateRequired(descriptor.Name, "name", result);
			if (descriptor.Description == null)
			{
				result.AddError("description", "Description must be a string.");
			}
			if (descriptor.ContractVersion == 1 && descriptor.Platform != "windows")
			{
				result.AddError("platform", "Tool-owned descriptor contract version 1 requires platform 'windows'.");
			}
			if (descriptor.ContractVersion == 2 && descriptor.Platform is not ("windows" or "macos"))
			{
				result.AddError("platform", "Tool-owned descriptor contract version 2 requires platform 'windows' or 'macos'.");
			}
			if (descriptor.LifecycleOwner != "tool")
			{
				result.AddError("lifecycleOwner", "A tool-owned descriptor requires lifecycleOwner 'tool'.");
			}
			return result;
		}

		static ToolManifestValidationResult ValidateCore(ToolConfig config, DirectoryReference? packageDir, string? marketplaceVersion, bool allowToolOwned)
		{
			ToolManifestValidationResult result = new ToolManifestValidationResult();
			ValidateLifecycle(config, allowToolOwned, result);
			ValidateRelativeFile(config.Icon, "icon", packageDir, required: false, result);
			ValidateInstalledVersion(config, marketplaceVersion, result);
			ValidateRunCommand(config.RunCommand, "runCommand", result);
			ValidateCloseCommands(config, result);
			ValidateLaunchHelpers(config.RunCommand, "runCommand", true, result);
			ValidateLaunchHelpers(config.InstallCommand, "installCommand", false, result);
			ValidateLaunchHelpers(config.UpdateCommand, "updateCommand", false, result);
			ValidateLaunchHelpers(config.UninstallCommand, "uninstallCommand", false, result);
			ValidateNoMsiexec(config, result);
			ValidateManagedLaunchers(config, result);
			ValidateMenuLaunchHelpers(config.PopupMenu, "popupMenu", result);
			ValidateExtensions(config.ToolExtensions, packageDir, result);
			return result;
		}

		// Wherever Toolbox would start msiexec from a command, of any kind, it runs it only to uninstall a product by its braced product code.
		// A warning keeps already installed tools loadable so their other commands still work. MCP refuses every msiexec form, product-code
		// removal included. Only msiexec started directly is recognized. A tool-owned descriptor is validated through the same path.
		static void ValidateNoMsiexec(ToolConfig config, ToolManifestValidationResult result)
		{
			foreach ((ToolCommand? command, string path) in new[] { (config.InstallCommand, "installCommand"), (config.UpdateCommand, "updateCommand"), (config.UninstallCommand, "uninstallCommand"), (config.PostInstallCommand, "postInstallCommand"), (config.RunCommand, "runCommand"), (config.CloseCommand, "closeCommand"), (config.CloseMcp?.ProxyCommand, "closeMcp.proxyCommand") })
			{
				WarnIfCommandRunsMsiexecPackage(command, path, result);
			}
			WarnIfMenuRunsMsiexecPackage(config.PopupMenu, "popupMenu", result);
			foreach ((string id, ToolLauncher? launcher) in config.Launchers ?? new Dictionary<string, ToolLauncher>())
			{
				WarnIfCommandRunsMsiexecPackage(launcher?.Command, $"launchers.{id}.command", result);
			}
		}

		static void WarnIfCommandRunsMsiexecPackage(ToolCommand? command, string path, ToolManifestValidationResult result)
		{
			if (command == null)
			{
				return;
			}
			if (ToolCommand.IsWindowsInstallerExecutable(command.FileName) && !ToolCommand.IsProductCodeUninstall(command.Arguments, out string? disallowedArgument))
			{
				result.AddWarning($"{path}.fileName", $"This command {ToolCommand.DescribeWindowsInstallerRefusal(disallowedArgument)}. Toolbox starts msiexec from a command only to uninstall a product by its braced product code, for example msiexec /x {{ProductCode}} /qn, with optional quiet, restart and logging options and the REBOOT, REBOOTPROMPT, MSIRESTARTMANAGERCONTROL, MSIDISABLERMRESTART, MSIRMSHUTDOWN, ALLUSERS and REMOVE properties. Arguments may not contain quotes, or spaces except in a log file path. Declare an MSI in installer so Toolbox can verify the package before Windows Installer runs it.");
			}
			for (int index = 0; index < (command.Children?.Count ?? 0); index++)
			{
				WarnIfCommandRunsMsiexecPackage(command.Children![index], $"{path}[{index}]", result);
			}
		}

		static void WarnIfMenuRunsMsiexecPackage(ToolMenuItem? menu, string path, ToolManifestValidationResult result)
		{
			if (menu == null)
			{
				return;
			}
			WarnIfCommandRunsMsiexecPackage(menu.Command, $"{path}.command", result);
			for (int index = 0; index < (menu.Children?.Count ?? 0); index++)
			{
				WarnIfMenuRunsMsiexecPackage(menu.Children![index], $"{path}.children[{index}]", result);
			}
		}

		static void ValidateManagedLaunchers(ToolConfig config, ToolManifestValidationResult result)
		{
			if (config.PostInstallCommand != null)
			{
				ValidateDirectCommand(config.PostInstallCommand, "postInstallCommand", result);
				if (config.Installer != null || config.LifecycleOwner == "tool")
				{
					result.AddError("postInstallCommand", "postInstallCommand requires a Toolbox-managed archive deployment.");
				}
			}
			if (config.Launchers == null)
			{
				return;
			}
			if (config.LifecycleOwner == "tool" || config.Installer != null)
			{
				result.AddError("launchers", "Stable launchers require a Toolbox-managed archive Current deployment.");
			}
			HashSet<string> ids = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			HashSet<string> aliases = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			HashSet<string> menuNames = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach ((string id, ToolLauncher? launcher) in config.Launchers)
			{
				string path = $"launchers.{id}";
				if (!ToolLaunchPaths.IsIdentifier(id) || !ids.Add(id))
				{
					result.AddError(path, "Launcher IDs must be distinct portable file names of at most 64 ASCII letters, digits, hyphens, underscores or periods. A period cannot start or end the ID. Windows device names are reserved.");
				}
				if (launcher == null)
				{
					result.AddError(path, "A launcher declaration must be an object.");
					continue;
				}
				ValidateDirectCommand(launcher.Command, path + ".command", result);
				if (launcher.CommandAlias != null && (!ToolLaunchPaths.IsIdentifier(launcher.CommandAlias) || !aliases.Add(launcher.CommandAlias)))
				{
					result.AddError(path + ".commandAlias", "Command aliases must be distinct portable identifiers. Windows device names are reserved.");
				}
				if (launcher.StartMenuName != null && (!ToolLaunchPaths.IsShortcutName(launcher.StartMenuName) || !menuNames.Add(launcher.StartMenuName)))
				{
					result.AddError(path + ".startMenuName", "Start menu names must be distinct Windows file names without path separators, surrounding whitespace, a trailing period or a reserved device name.");
				}
			}
		}

		static void ValidateCloseCommands(ToolConfig config, ToolManifestValidationResult result)
		{
			if (config.CloseCommand != null)
			{
				ValidateDirectCommand(config.CloseCommand, "closeCommand", result);
				if (config.CloseMcp != null)
				{
					result.AddError("closeMcp", "Declare either closeCommand or closeMcp, not both.");
				}
			}
			if (config.CloseMcp is not ToolMcpCloseCommand mcp)
			{
				return;
			}
			ValidateRequired(mcp.Tool, "closeMcp.tool", result);
			if ((mcp.Url == null) == (mcp.ProxyCommand == null))
			{
				result.AddError("closeMcp", "Declare either a running server URL or a stdio proxy command.");
			}
			if (mcp.Url != null && !Regex.IsMatch(mcp.Url, @"^%[^%]+%", RegexOptions.CultureInvariant)
				&& (!Uri.TryCreate(mcp.Url, UriKind.Absolute, out Uri? endpoint) || endpoint.Scheme is not ("http" or "https") || endpoint.UserInfo.Length != 0))
			{
				result.AddError("closeMcp.url", "Use an HTTP or HTTPS MCP endpoint without embedded credentials, or an environment variable containing that endpoint.");
			}
			if (mcp.ProxyCommand != null)
			{
				ValidateDirectCommand(mcp.ProxyCommand, "closeMcp.proxyCommand", result);
				if (mcp.HeaderEnvironmentVariables?.Count > 0)
				{
					result.AddError("closeMcp.headerEnvironmentVariables", "HTTP headers require a running HTTP server URL.");
				}
			}
			foreach ((string header, string variable) in mcp.HeaderEnvironmentVariables ?? new Dictionary<string, string>())
			{
				if (String.IsNullOrWhiteSpace(header) || String.IsNullOrWhiteSpace(variable)
					|| header.Any(Char.IsControl) || variable.Any(character => Char.IsControl(character) || character == '='))
				{
					result.AddError("closeMcp.headerEnvironmentVariables", "Map HTTP header names to non-empty environment variable names without control characters.");
				}
			}
		}

		static void ValidateDirectCommand(ToolCommand? command, string path, ToolManifestValidationResult result)
		{
			if (command == null)
			{
				result.AddError(path, "A direct command object is required.");
				return;
			}
			ValidateRunCommand(command, path, result);
			if (command.Children != null || command.LaunchHelper != null || command.WorkspaceTool || command.RequiredProjectPaths != null || command.Name != null)
			{
				result.AddError(path, "Use a direct command without launch profiles, workspace expansion or a terminal helper.");
			}
			if (command.FileName?.Contains('\0', StringComparison.Ordinal) == true
				|| command.WorkingDirectory?.Contains('\0', StringComparison.Ordinal) == true
				|| command.Arguments?.Any(argument => argument == null || argument.Contains('\0', StringComparison.Ordinal)) == true)
			{
				result.AddError(path, "Command values cannot contain null characters, and arguments must be strings.");
			}
		}

		static void ValidateLifecycle(ToolConfig config, bool allowToolOwned, ToolManifestValidationResult result)
		{
			if (config.LifecycleOwner == null || config.LifecycleOwner == "managed")
			{
				if (config.ExternalInstallation != null)
				{
					result.AddError("externalInstallation", "External installation metadata requires lifecycleOwner 'tool'.");
				}
				return;
			}
			if (config.LifecycleOwner != "tool")
			{
				result.AddError("lifecycleOwner", "Expected lifecycleOwner 'managed' or 'tool'. Unknown owners cannot use managed installation.");
				return;
			}
			if (!allowToolOwned)
			{
				result.AddError("lifecycleOwner", "Tool-owned integration requires a versioned descriptor. A managed application package cannot declare tool ownership.");
			}
			if (config.Installer != null)
			{
				result.AddError("installer", "A tool-owned descriptor cannot declare a Toolbox-managed installer.");
			}
			if (config.UpdateCommand != null)
			{
				result.AddError("updateCommand", "The application owner maintains updates. Remove the Toolbox update command.");
			}
			if (config.RunCommand == null)
			{
				result.AddError("runCommand", "A tool-owned descriptor requires an explicit application launch command.");
			}
			ToolExternalInstallationConfig? installation = config.ExternalInstallation;
			if (installation == null)
			{
				result.AddError("externalInstallation", "A tool-owned descriptor requires external installation identity.");
				return;
			}
			ValidateRequired(installation.OwnerName, "externalInstallation.ownerName", result);
			if (installation.SourceName != null)
			{
				ValidateRequired(installation.SourceName, "externalInstallation.sourceName", result);
			}
			if (config is ToolOwnedToolDescriptor { ContractVersion: 2 })
			{
				ValidateRequired(installation.AdapterId, "externalInstallation.adapterId", result);
				if (installation.AdapterId != null && (installation.AdapterId.Length > 64 || installation.AdapterId.Any(character => !Char.IsAsciiLetterOrDigit(character) && character != '-')))
				{
					result.AddError("externalInstallation.adapterId", "Use a fixed adapter identifier of at most 64 ASCII letters, digits or hyphens.");
				}
				if (!String.IsNullOrEmpty(installation.ExecutablePath) || config.InstallCommand != null || config.UninstallCommand != null)
				{
					result.AddError("externalInstallation", "Version 2 resolves installation and launch identity through its fixed adapter. Omit executablePath, installCommand and uninstallCommand.");
				}
			}
			else
			{
				ValidateExternalExecutablePath(installation.ExecutablePath, "externalInstallation.executablePath", result);
				if (installation.AdapterId != null)
				{
					result.AddError("externalInstallation.adapterId", "Fixed adapters require descriptor contract version 2.");
				}
			}
			ValidateOwnerUrl(installation.SetupUrl, "externalInstallation.setupUrl", result);
			ValidateOwnerUrl(installation.ManagementUrl, "externalInstallation.managementUrl", result);
			if (config.InstallCommand != null && installation.SetupUrl != null)
			{
				result.AddError("installCommand", "Declare one setup entry point: installCommand or externalInstallation.setupUrl.");
			}
		}

		static void ValidateExternalExecutablePath(string? path, string propertyPath, ToolManifestValidationResult result)
		{
			ValidateRequired(path, propertyPath, result);
			if (String.IsNullOrWhiteSpace(path))
			{
				return;
			}
			if (!Regex.IsMatch(path, ToolExternalInstallationConfig.ExecutablePathPattern, RegexOptions.CultureInvariant))
			{
				result.AddError(propertyPath, "Declare a fully qualified Windows .exe path, optionally starting with an environment reference. Relative paths and PATH lookup are not supported.");
			}
		}

		static void ValidateOwnerUrl(string? value, string propertyPath, ToolManifestValidationResult result)
		{
			if (value == null)
			{
				return;
			}
			if (value != value.Trim() || !Uri.TryCreate(value, UriKind.Absolute, out Uri? uri)
				|| !uri.IsWellFormedOriginalString() || uri.Scheme != Uri.UriSchemeHttps
				|| String.IsNullOrEmpty(uri.Host) || !String.IsNullOrEmpty(uri.UserInfo))
			{
				result.AddError(propertyPath, "Use an absolute HTTPS owner destination without embedded credentials.");
			}
		}

		static void ValidateLaunchHelpers(ToolCommand? command, string path, bool allowHelper, ToolManifestValidationResult result)
		{
			if (command == null)
			{
				return;
			}
			if (command.LaunchHelper != null && (!allowHelper || command.Children != null || command.LaunchHelper != "terminal"))
			{
				result.AddError($"{path}.launchHelper", "launchHelper must be 'terminal' and is only supported on runCommand leaves.");
			}
			if (command.Children != null)
			{
				for (int index = 0; index < command.Children.Count; index++)
				{
					ToolCommand? child = command.Children[index];
					if (child?.Children != null)
					{
						result.AddError($"{path}[{index}]", "Nested launch profile containers are not supported.");
						continue;
					}
					ValidateLaunchHelpers(child, $"{path}[{index}]", allowHelper, result);
				}
			}
		}

		static void ValidateMenuLaunchHelpers(ToolMenuItem? menu, string path, ToolManifestValidationResult result)
		{
			if (menu == null)
			{
				return;
			}
			ValidateLaunchHelpers(menu.Command, $"{path}.command", false, result);
			if (menu.Children != null)
			{
				for (int index = 0; index < menu.Children.Count; index++)
				{
					ValidateMenuLaunchHelpers(menu.Children[index], $"{path}.children[{index}]", result);
				}
			}
		}

		static void ValidateInstalledVersion(ToolConfig config, string? marketplaceVersion, ToolManifestValidationResult result)
		{
			ToolInstalledVersionConfig? installedVersion = config.InstalledVersion;
			if (installedVersion == null)
			{
				return;
			}

			int authorityCount = 0;
			authorityCount += installedVersion.WindowsFileVersionPath != null ? 1 : 0;
			authorityCount += installedVersion.WindowsProductVersionPath != null ? 1 : 0;
			authorityCount += installedVersion.WindowsMsiProductVersion.HasValue ? 1 : 0;
			authorityCount += installedVersion.WindowsArpDisplayVersion != null ? 1 : 0;
			if (authorityCount != 1)
			{
				result.AddError("installedVersion", "Exactly one installed-version authority is required.");
				return;
			}

			if (installedVersion.WindowsFileVersionPath != null)
			{
				ValidateWindowsVersionPath(installedVersion.WindowsFileVersionPath, "installedVersion.windowsFileVersionPath", result);
				return;
			}

			if (installedVersion.WindowsProductVersionPath != null)
			{
				ValidateWindowsVersionPath(installedVersion.WindowsProductVersionPath, "installedVersion.windowsProductVersionPath", result);
				return;
			}

			if (installedVersion.WindowsMsiProductVersion.HasValue)
			{
				ValidateWindowsMsiProductVersion(config.Installer, installedVersion.WindowsMsiProductVersion.Value, marketplaceVersion, result);
				return;
			}

			ValidateWindowsArpDisplayVersion(installedVersion.WindowsArpDisplayVersion!, result);
		}

		static void ValidateWindowsVersionPath(string windowsVersionPath, string propertyPath, ToolManifestValidationResult result)
		{
			ValidateRequired(windowsVersionPath, propertyPath, result);
			if (String.IsNullOrWhiteSpace(windowsVersionPath)
				|| !String.Equals(windowsVersionPath, windowsVersionPath.Trim(), StringComparison.Ordinal))
			{
				return;
			}

			string validationPath = Regex.Replace(windowsVersionPath, "%[^%]+%", match => match.Index == 0 ? @"C:\Environment" : "Environment", RegexOptions.CultureInvariant);
			if (IsFullyQualifiedWindowsPath(validationPath)
				|| (!validationPath.Contains('\\') && !validationPath.Contains('/') && validationPath.IndexOf(':') < 0))
			{
				return;
			}

			result.AddError(propertyPath, "Path must be an absolute Windows path, an environment-expanded path, or a bare executable name.");
		}

		static void ValidateWindowsMsiProductVersion(ToolInstallerConfig? installer, bool authority, string? marketplaceVersion, ToolManifestValidationResult result)
		{
			if (!authority)
			{
				result.AddError("installedVersion.windowsMsiProductVersion", "Value must be true.");
			}
			if (installer == null || !String.Equals(installer.Type, "msi", StringComparison.Ordinal))
			{
				result.AddError("installedVersion.windowsMsiProductVersion", "MSI ProductVersion requires an installer type of 'msi'.");
			}
			if (marketplaceVersion != null && !MsiProductVersion.IsValid(marketplaceVersion))
			{
				result.AddError("installedVersion.windowsMsiProductVersion", "Marketplace version must be a valid MSI ProductVersion.");
			}
		}

		static void ValidateWindowsArpDisplayVersion(WindowsArpDisplayVersionConfig config, ToolManifestValidationResult result)
		{
			ValidateRequired(config.Hive, "installedVersion.windowsArpDisplayVersion.hive", result);
			ValidateRequired(config.View, "installedVersion.windowsArpDisplayVersion.view", result);
			ValidateRequired(config.Key, "installedVersion.windowsArpDisplayVersion.key", result);
			if (!String.Equals(config.Hive, "currentUser", StringComparison.Ordinal)
				&& !String.Equals(config.Hive, "localMachine", StringComparison.Ordinal))
			{
				result.AddError("installedVersion.windowsArpDisplayVersion.hive", "Hive must be currentUser or localMachine.");
			}
			if (!String.Equals(config.View, "registry32", StringComparison.Ordinal)
				&& !String.Equals(config.View, "registry64", StringComparison.Ordinal))
			{
				result.AddError("installedVersion.windowsArpDisplayVersion.view", "View must be registry32 or registry64.");
			}
		}

		static void ValidateRunCommand(ToolCommand? command, string basePath, ToolManifestValidationResult result)
		{
			if (command?.Children != null)
			{
				if (command.Children.Count == 0)
				{
					result.AddError(basePath, "A runCommand profile array must contain at least one command.");
				}
				if (command.WorkspaceTool || command.RequiredProjectPaths != null)
				{
					result.AddError(basePath, "A runCommand profile array cannot itself set workspaceTool or requiredProjectPaths. Set them on one entry.");
				}
				if (command.Children.Count(child => child?.WorkspaceTool == true) > 1)
				{
					result.AddError(basePath, "A runCommand profile array can include at most one workspaceTool entry.");
				}
				for (int index = 0; index < command.Children.Count; index++)
				{
					ValidateRunCommand(command.Children[index], $"{basePath}[{index}]", result);
				}
				return;
			}

			if (command != null && String.IsNullOrWhiteSpace(command.FileName))
			{
				result.AddError($"{basePath}.fileName", "fileName must be non-empty.");
			}

			if (command?.RequiredProjectPaths == null)
			{
				return;
			}

			if (!command.WorkspaceTool)
			{
				result.AddError($"{basePath}.requiredProjectPaths", "requiredProjectPaths requires workspaceTool to be true.");
			}

			for (int idx = 0; idx < command.RequiredProjectPaths.Count; idx++)
			{
				string? requiredPath = command.RequiredProjectPaths[idx];
				if (!ToolCommand.IsValidRequiredProjectPath(requiredPath)
					|| (requiredPath != null && (Path.IsPathRooted(requiredPath) || IsCrossPlatformRootedPath(requiredPath))))
				{
					result.AddError($"{basePath}.requiredProjectPaths[{idx}]", "Required project paths must be project-relative paths that use forward slashes and do not contain parent traversal.");
				}
			}
		}

		static void ValidateExtensions(List<ToolExtensionConfig>? extensions, DirectoryReference? packageDir, ToolManifestValidationResult result)
		{
			if (extensions == null)
			{
				return;
			}

			HashSet<string> extensionIdentities = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			for (int idx = 0; idx < extensions.Count; idx++)
			{
				string basePath = $"toolExtensions[{idx}]";
				ToolExtensionConfig? extension = extensions[idx];
				if (extension == null)
				{
					result.AddError(basePath, "Extension declarations must be objects.");
					continue;
				}

				string host = extension.Host?.Trim() ?? String.Empty;
				string kind = extension.Kind?.Trim() ?? String.Empty;
				string id = extension.Id?.Trim() ?? String.Empty;
				string management = extension.Management?.Trim() ?? String.Empty;
				string policy = extension.Policy?.Trim() ?? String.Empty;
				ValidateRequired(extension.Host, $"{basePath}.host", result);
				ValidateRequired(extension.Kind, $"{basePath}.kind", result);
				ValidateRequired(extension.Id, $"{basePath}.id", result);
				ValidateNoSurroundingWhitespace(extension.Management, $"{basePath}.management", result);
				ValidateNoSurroundingWhitespace(extension.Policy, $"{basePath}.policy", result);
				if (!String.IsNullOrWhiteSpace(host)
					&& !String.IsNullOrWhiteSpace(kind)
					&& !String.IsNullOrWhiteSpace(id)
					&& !extensionIdentities.Add($"{host}\u001f{kind}\u001f{id}"))
				{
					result.AddError($"{basePath}.id", "Extension host, kind, and id must be unique.");
				}

				if (!IsKnownManagement(management))
				{
					result.AddError($"{basePath}.management", $"Unknown management value '{extension.Management}'.");
				}
				if (!IsKnownPolicy(policy))
				{
					result.AddError($"{basePath}.policy", $"Unknown policy value '{extension.Policy}'.");
				}

				if (IsVsCodeHost(host))
				{
					ValidateVsCodeExtension(extension, kind, management, basePath, result);
				}
				if (IsClaudePlugin(host, kind))
				{
					ValidateClaudePlugin(extension, basePath, result);
				}

				bool sourcePathRequired = IsVsCodeHost(host)
					&& management.Equals("install", StringComparison.OrdinalIgnoreCase)
					&& kind.Equals("vsix", StringComparison.OrdinalIgnoreCase);
				ValidateRelativeFile(extension.SourcePath, $"{basePath}.sourcePath", packageDir, sourcePathRequired, result);
				ValidateParameters(extension.Parameters, $"{basePath}.parameters", result);
				ValidateRelativeFile(extension.Icon, $"{basePath}.icon", packageDir, required: false, result);
			}
		}

		static void ValidateVsCodeExtension(ToolExtensionConfig extension, string kind, string management, string basePath, ToolManifestValidationResult result)
		{
			bool isInstall = String.Equals(management, "install", StringComparison.OrdinalIgnoreCase);
			bool isVsix = String.Equals(kind, "vsix", StringComparison.OrdinalIgnoreCase);
			bool isEditorExtension = String.Equals(kind, "editorExtension", StringComparison.OrdinalIgnoreCase);
			if (!isVsix && !isEditorExtension)
			{
				result.AddWarning($"{basePath}.kind", $"VS Code extension kind '{extension.Kind}' is not handled by Toolbox.");
			}
			if (isInstall && isEditorExtension && String.IsNullOrWhiteSpace(extension.Id))
			{
				result.AddError($"{basePath}.id", "VS Code editorExtension install requires an extension id.");
			}
		}

		static void ValidateClaudePlugin(ToolExtensionConfig extension, string basePath, ToolManifestValidationResult result)
		{
			if (extension.Id?.Contains('@', StringComparison.Ordinal) == true)
			{
				result.AddError($"{basePath}.id", "Claude plugin id should be the bundle id only. Use parameters.marketplaceName for a non-default marketplace.");
			}
			if (extension.Parameters != null)
			{
				foreach (KeyValuePair<string, string> parameter in extension.Parameters)
				{
					if (parameter.Key.Equals("scope", StringComparison.OrdinalIgnoreCase)
						&& parameter.Value != null
						&& !parameter.Value.Equals("user", StringComparison.OrdinalIgnoreCase))
					{
						result.AddError($"{basePath}.parameters.{parameter.Key}", "Claude plugin install currently supports only user scope through Toolbox.");
					}
				}

				bool hasMarketplaceUrl = extension.Parameters.Keys.Any(x => x.Equals("marketplaceUrl", StringComparison.OrdinalIgnoreCase));
				bool hasMarketplaceName = extension.Parameters.Keys.Any(x => x.Equals("marketplaceName", StringComparison.OrdinalIgnoreCase));
				if (hasMarketplaceUrl && !hasMarketplaceName)
				{
					result.AddWarning($"{basePath}.parameters.marketplaceUrl", "Claude plugin marketplaceUrl should be paired with marketplaceName so install and marketplace registration use the same source.");
				}
			}
		}

		static void ValidateParameters(Dictionary<string, string>? parameters, string basePath, ToolManifestValidationResult result)
		{
			if (parameters == null)
			{
				return;
			}

			HashSet<string> parameterKeys = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (KeyValuePair<string, string> pair in parameters)
			{
				if (String.IsNullOrWhiteSpace(pair.Key))
				{
					result.AddError(basePath, "Parameter keys must not be empty.");
					continue;
				}
				if (!IsValidParameterKey(pair.Key))
				{
					result.AddError($"{basePath}.{pair.Key}", "Parameter keys may contain only ASCII letters, digits, and underscores.");
				}
				if (!parameterKeys.Add(pair.Key))
				{
					result.AddError($"{basePath}.{pair.Key}", "Parameter keys must be unique without regard to case.");
				}
				if (pair.Value == null)
				{
					result.AddError($"{basePath}.{pair.Key}", "Parameter values must be strings.");
				}
			}
		}

		static void ValidateRequired(string? value, string path, ToolManifestValidationResult result)
		{
			if (String.IsNullOrWhiteSpace(value))
			{
				result.AddError(path, "Value is required.");
			}
			else
			{
				ValidateNoSurroundingWhitespace(value, path, result);
			}
		}

		static void ValidateNoSurroundingWhitespace(string? value, string path, ToolManifestValidationResult result)
		{
			if (!String.IsNullOrWhiteSpace(value)
				&& !String.Equals(value, value.Trim(), StringComparison.Ordinal))
			{
				result.AddError(path, "Value must not contain leading or trailing whitespace.");
			}
		}

		static void ValidateRelativeFile(string? path, string validationPath, DirectoryReference? packageDir, bool required, ToolManifestValidationResult result)
		{
			if (String.IsNullOrWhiteSpace(path))
			{
				if (required)
				{
					result.AddError(validationPath, "Relative file path is required.");
				}
				return;
			}

			if (HasInvalidPathCharacters(path))
			{
				result.AddError(validationPath, "Path is invalid.");
				return;
			}
			if (Path.IsPathRooted(path) || IsCrossPlatformRootedPath(path))
			{
				result.AddError(validationPath, "Path must be relative to the tool package directory.");
				return;
			}
			if (path.Contains('\\'))
			{
				result.AddError(validationPath, "Path must use forward slashes.");
				return;
			}
			if (HasParentTraversal(path))
			{
				result.AddError(validationPath, "Path must not contain parent directory traversal.");
				return;
			}
			if (packageDir == null)
			{
				return;
			}

			try
			{
				FileReference file = FileReference.Combine(packageDir, path);
				if (!file.IsUnderDirectory(packageDir))
				{
					result.AddError(validationPath, "Path must stay inside the tool package directory.");
					return;
				}
				if (!FileReference.Exists(file))
				{
					result.AddError(validationPath, $"File does not exist: {file.FullName}");
				}
			}
			catch (ArgumentException)
			{
				result.AddError(validationPath, "Path is invalid.");
			}
			catch (NotSupportedException)
			{
				result.AddError(validationPath, "Path is invalid.");
			}
			catch (PathTooLongException)
			{
				result.AddError(validationPath, "Path is invalid.");
			}
		}

		static bool IsKnownManagement(string value)
			=> value.Equals("informational", StringComparison.OrdinalIgnoreCase)
				|| value.Equals("guide", StringComparison.OrdinalIgnoreCase)
				|| value.Equals("install", StringComparison.OrdinalIgnoreCase);

		static bool IsKnownPolicy(string value)
			=> value.Equals("optional", StringComparison.OrdinalIgnoreCase)
				|| value.Equals("recommended", StringComparison.OrdinalIgnoreCase)
				|| value.Equals("required", StringComparison.OrdinalIgnoreCase);

		static bool IsVsCodeHost(string? value)
			=> value != null
				&& value.Equals("vscode", StringComparison.OrdinalIgnoreCase);

		static bool IsClaudePlugin(string host, string kind)
			=> (host.Equals("claudeCode", StringComparison.OrdinalIgnoreCase)
					|| host.Equals("claude", StringComparison.OrdinalIgnoreCase)
					|| host.Equals("claudePlugins", StringComparison.OrdinalIgnoreCase))
				&& kind.Equals("claudePlugin", StringComparison.OrdinalIgnoreCase);

		static bool IsValidParameterKey(string key)
			=> key.All(x => Char.IsAsciiLetterOrDigit(x) || x == '_');

		static bool HasParentTraversal(string path)
			=> path.Replace('\\', '/')
				.Split('/', StringSplitOptions.RemoveEmptyEntries)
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

		static bool IsCrossPlatformRootedPath(string path)
		{
			string normalizedPath = path.Replace('\\', '/');
			return normalizedPath.StartsWith("/", StringComparison.Ordinal)
				|| (normalizedPath.Length >= 2 && Char.IsAsciiLetter(normalizedPath[0]) && normalizedPath[1] == ':');
		}

		static bool IsFullyQualifiedWindowsPath(string path)
		{
			string normalizedPath = path.Replace('/', '\\');
			return normalizedPath.StartsWith(@"\\", StringComparison.Ordinal)
				|| (normalizedPath.Length >= 3 && Char.IsAsciiLetter(normalizedPath[0]) && normalizedPath[1] == ':' && normalizedPath[2] == '\\');
		}
	}
}
