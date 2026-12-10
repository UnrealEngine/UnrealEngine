// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.Json;
using EpicGames.Core;

namespace UnrealToolbox
{
	/// <summary>
	/// Writes the Toolbox tool manifest JSON schema.
	/// </summary>
	public static class ToolManifestSchema
	{
		/// <summary>
		/// Writes the schema to a file.
		/// </summary>
		public static void Write(FileReference file)
			=> Write(file, toolOwned: false);

		/// <summary>Writes the selected managed-manifest or tool-owned-descriptor schema to a file.</summary>
		public static void Write(FileReference file, bool toolOwned)
		{
			if (file.Directory != null)
			{
				DirectoryReference.CreateDirectory(file.Directory);
			}
			using FileStream stream = FileReference.Open(file, FileMode.Create);
			Write(stream, toolOwned);
		}

		/// <summary>
		/// Writes the schema to a stream.
		/// </summary>
		public static void Write(Stream stream)
			=> Write(stream, toolOwned: false);

		/// <summary>Writes the selected managed-manifest or tool-owned-descriptor schema to a stream.</summary>
		public static void Write(Stream stream, bool toolOwned)
		{
			using Utf8JsonWriter writer = new Utf8JsonWriter(stream, new JsonWriterOptions { Indented = true });
			writer.WriteStartObject();
			writer.WriteString("$schema", "https://json-schema.org/draft/2020-12/schema");
			writer.WriteString("$id", toolOwned ? "https://epicgames.com/unreal-toolbox/ToolOwnedTool.schema.json" : "https://epicgames.com/unreal-toolbox/Toolbox.schema.json");
			writer.WriteString("title", toolOwned ? "UnrealToolbox tool-owned descriptor" : "UnrealToolbox tool manifest");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);

			writer.WriteStartObject("properties");
			WriteEnumProperty(writer, "lifecycleOwner", "Application lifecycle authority. Omission retains managed behavior.", new[] { toolOwned ? "tool" : "managed" });
			if (toolOwned)
			{
				WriteToolOwnedProperties(writer);
			}
			WriteMenuItemProperty(writer, "popupMenu", "Popup menu item for the tool.");
			WriteBooleanProperty(writer, "manualInstall", "Whether the install or uninstall for this tool needs to be triggered manually.");
			WriteBooleanProperty(writer, "requiresElevation", "Whether the install or uninstall for this tool needs administrator or root privileges.");
			WriteBooleanProperty(writer, "hidden", "Whether the install or uninstall process window should be hidden.");
			WriteStringProperty(writer, "icon", "Relative path to an image displayed for this tool in the catalog UI.");
			WriteInstallerProperty(writer);
			WriteInstalledVersionProperty(writer);
			WriteToolCommandProperty(writer, "installCommand", "Command to run when installing.");
			WriteToolCommandProperty(writer, "updateCommand", "Command to run when updating in place.");
			WriteToolCommandProperty(writer, "uninstallCommand", "Command to run when uninstalling.");
			WriteToolCommandProperty(writer, "closeCommand", "Direct command or helper that requests graceful closure of the running application. Exit is verified separately.");
			WriteMcpCloseProperty(writer);
			if (!toolOwned)
			{
				WriteToolCommandProperty(writer, "postInstallCommand", "Archive finalization command run after stable registrations and Current are durable. Failure retains the deployment for explicit retry.");
				WriteLaunchersProperty(writer);
			}
			WriteRunCommandProperty(writer);
			WriteToolExtensionsProperty(writer);
			writer.WriteEndObject();
			if (toolOwned)
			{
				WriteToolOwnedRequirements(writer);
			}
			WriteInstallerDependencies(writer);
			if (!toolOwned)
			{
				writer.WriteStartObject("not");
				writer.WriteStartArray("required");
				writer.WriteStringValue("closeCommand");
				writer.WriteStringValue("closeMcp");
				writer.WriteEndArray();
				writer.WriteEndObject();
			}

			writer.WriteStartObject("if");
			writer.WriteStartArray("required");
			writer.WriteStringValue("installedVersion");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("installedVersion");
			writer.WriteStartArray("required");
			writer.WriteStringValue("windowsMsiProductVersion");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("windowsMsiProductVersion");
			writer.WriteBoolean("const", true);
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();

			writer.WriteStartObject("then");
			writer.WriteStartArray("required");
			writer.WriteStringValue("installer");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("installer");
			writer.WriteStartArray("required");
			writer.WriteStringValue("type");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("type");
			writer.WriteString("const", "msi");
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();

			writer.WriteStartObject("$defs");
			WriteToolCommandDefinition(writer, "toolCommand", includeProfileName: false, includeWorkspaceTool: false);
			WriteToolCommandDefinition(writer, "workspaceToolCommand", includeProfileName: true, includeWorkspaceTool: true);
			WriteToolCommandDefinition(writer, "launchProfile", includeProfileName: true, includeWorkspaceTool: false);
			WriteLauncherDefinition(writer);
			WriteInstallerDefinition(writer);
			WriteInstalledVersionDefinition(writer);
			WriteToolMenuItemDefinition(writer);
			WriteToolExtensionDefinition(writer);
			writer.WriteEndObject();

			writer.WriteEndObject();
		}

		static void WriteMcpCloseProperty(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("closeMcp");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartArray("required");
			writer.WriteStringValue("tool");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			WriteStringProperty(writer, "url", "Running MCP server HTTP endpoint. Environment references are expanded when invoked.");
			WriteToolCommandProperty(writer, "proxyCommand", "Stdio proxy that reaches the running application's MCP server.");
			WriteStringProperty(writer, "tool", "Exact MCP tool name that requests application closure.");
			writer.WriteStartObject("arguments");
			writer.WriteString("type", "object");
			writer.WriteEndObject();
			writer.WriteStartObject("headerEnvironmentVariables");
			writer.WriteString("type", "object");
			writer.WriteStartObject("additionalProperties");
			writer.WriteString("type", "string");
			writer.WriteNumber("minLength", 1);
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteStartArray("oneOf");
			foreach ((string required, string excluded) in new[] { ("url", "proxyCommand"), ("proxyCommand", "url") })
			{
				writer.WriteStartObject();
				writer.WriteStartArray("required");
				writer.WriteStringValue(required);
				writer.WriteEndArray();
				writer.WriteStartObject("not");
				writer.WriteStartArray("required");
				writer.WriteStringValue(excluded);
				writer.WriteEndArray();
				writer.WriteEndObject();
				writer.WriteEndObject();
			}
			writer.WriteEndArray();
			writer.WriteEndObject();
		}

		static void WriteToolOwnedProperties(Utf8JsonWriter writer)
		{
			const string RequiredTextPattern = @"^\S(?:[\s\S]*\S)?(?![\s\S])";
			writer.WriteStartObject("contractVersion");
			writer.WriteStartArray("enum");
			writer.WriteNumberValue(1);
			writer.WriteNumberValue(2);
			writer.WriteEndArray();
			writer.WriteEndObject();
			foreach (string field in new[] { "id", "revision", "name", "description" })
			{
				writer.WriteStartObject(field);
				writer.WriteString("type", "string");
				if (field != "description")
				{
					writer.WriteNumber("minLength", 1);
				}
				if (field == "id")
				{
					writer.WriteNumber("maxLength", 64);
					writer.WriteString("pattern", @"^[A-Za-z0-9_-](?:[A-Za-z0-9_.-]*[A-Za-z0-9_-])?(?![\s\S])");
				}
				else if (field != "description")
				{
					writer.WriteString("pattern", RequiredTextPattern);
				}
				if (field == "revision")
				{
					writer.WriteString("description", "Opaque integration revision. This is not an application version.");
				}
				writer.WriteEndObject();
			}
			WriteEnumProperty(writer, "platform", "Qualified application platform.", new[] { "windows", "macos" });
			writer.WriteStartObject("externalInstallation");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartArray("required");
			writer.WriteStringValue("ownerName");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			foreach (string field in new[] { "ownerName", "sourceName" })
			{
				writer.WriteStartObject(field);
				writer.WriteString("type", "string");
				writer.WriteNumber("minLength", 1);
				writer.WriteString("pattern", RequiredTextPattern);
				writer.WriteEndObject();
			}
			writer.WriteStartObject("executablePath");
			writer.WriteString("type", "string");
			writer.WriteEndObject();
			writer.WriteStartObject("adapterId");
			writer.WriteString("type", "string");
			writer.WriteNumber("maxLength", 64);
			writer.WriteString("pattern", @"^[A-Za-z0-9-]+(?![\s\S])");
			writer.WriteEndObject();
			foreach (string field in new[] { "setupUrl", "managementUrl" })
			{
				writer.WriteStartObject(field);
				writer.WriteString("type", "string");
				writer.WriteString("format", "uri");
				writer.WriteString("pattern", @"^[hH][tT][tT][pP][sS]://[^/?#@\s]+(?:[/?#]\S*)?(?![\s\S])");
				writer.WriteEndObject();
			}
			writer.WriteEndObject();
			writer.WriteEndObject();

		}

		static void WriteToolOwnedRequirements(Utf8JsonWriter writer)
		{
			writer.WriteStartArray("allOf");
			foreach (int version in new[] { 1, 2 })
			{
				writer.WriteStartObject();
				writer.WriteStartObject("if");
				writer.WriteStartObject("properties");
				writer.WriteStartObject("contractVersion");
				writer.WriteNumber("const", version);
				writer.WriteEndObject();
				writer.WriteEndObject();
				writer.WriteEndObject();
				writer.WriteStartObject("then");
				writer.WriteStartObject("properties");
				if (version == 1)
				{
					writer.WriteStartObject("platform");
					writer.WriteString("const", "windows");
					writer.WriteEndObject();
				}
				else
				{
					writer.WriteBoolean("installCommand", false);
					writer.WriteBoolean("uninstallCommand", false);
				}
				writer.WriteStartObject("externalInstallation");
				writer.WriteStartArray("required");
				writer.WriteStringValue(version == 1 ? "executablePath" : "adapterId");
				writer.WriteEndArray();
				writer.WriteStartObject("properties");
				writer.WriteStartObject("executablePath");
				if (version == 1)
				{
					writer.WriteString("pattern", ToolExternalInstallationConfig.ExecutablePathPattern);
				}
				else
				{
					writer.WriteNumber("maxLength", 0);
				}
				writer.WriteEndObject();
				if (version == 1)
				{
					writer.WriteBoolean("adapterId", false);
				}
				writer.WriteEndObject();
				writer.WriteEndObject();
				writer.WriteEndObject();
				writer.WriteEndObject();
				writer.WriteEndObject();
			}
			writer.WriteEndArray();
			writer.WriteStartArray("required");
			foreach (string field in new[] { "contractVersion", "id", "revision", "name", "platform", "lifecycleOwner", "externalInstallation", "runCommand" })
			{
				writer.WriteStringValue(field);
			}
			writer.WriteEndArray();
			writer.WriteStartObject("not");
			writer.WriteStartArray("anyOf");
			writer.WriteStartObject();
			writer.WriteStartArray("required");
			writer.WriteStringValue("closeCommand");
			writer.WriteStringValue("closeMcp");
			writer.WriteEndArray();
			writer.WriteEndObject();
			foreach (string field in new[] { "installer", "updateCommand" })
			{
				writer.WriteStartObject();
				writer.WriteStartArray("required");
				writer.WriteStringValue(field);
				writer.WriteEndArray();
				writer.WriteEndObject();
			}
			writer.WriteStartObject();
			writer.WriteStartArray("required");
			writer.WriteStringValue("installCommand");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("externalInstallation");
			writer.WriteStartArray("required");
			writer.WriteStringValue("setupUrl");
			writer.WriteEndArray();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndArray();
			writer.WriteEndObject();
		}

		static void WriteStringProperty(Utf8JsonWriter writer, string name, string description)
		{
			writer.WriteStartObject(name);
			writer.WriteString("type", "string");
			writer.WriteString("description", description);
			writer.WriteEndObject();
		}

		static void WriteBooleanProperty(Utf8JsonWriter writer, string name, string description)
		{
			writer.WriteStartObject(name);
			writer.WriteString("type", "boolean");
			writer.WriteString("description", description);
			writer.WriteEndObject();
		}

		static void WriteToolCommandProperty(Utf8JsonWriter writer, string name, string description)
		{
			writer.WriteStartObject(name);
			writer.WriteString("description", description);
			writer.WriteString("$ref", "#/$defs/toolCommand");
			writer.WriteEndObject();
		}

		static void WriteLaunchersProperty(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("launchers");
			writer.WriteString("type", "object");
			writer.WriteString("description", "Stable launcher declarations keyed by an immutable identifier. IDs, aliases and Start menu names must be distinct ignoring case.");
			writer.WriteStartObject("propertyNames");
			writer.WriteString("type", "string");
			writer.WriteNumber("maxLength", 64);
			writer.WriteString("pattern", ToolLaunchPaths.IdentifierPattern);
			writer.WriteEndObject();
			writer.WriteStartObject("additionalProperties");
			writer.WriteString("$ref", "#/$defs/launcher");
			writer.WriteEndObject();
			writer.WriteEndObject();
		}

		static void WriteLauncherDefinition(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("launcher");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartArray("required");
			writer.WriteStringValue("command");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			WriteToolCommandProperty(writer, "command", "Direct child command. Omitted workingDirectory preserves the caller's current directory.");
			writer.WriteStartObject("commandAlias");
			writer.WriteString("type", "string");
			writer.WriteNumber("maxLength", 64);
			writer.WriteString("pattern", ToolLaunchPaths.IdentifierPattern);
			writer.WriteString("description", "Optional command name in the Toolbox user command directory.");
			writer.WriteEndObject();
			writer.WriteStartObject("startMenuName");
			writer.WriteString("type", "string");
			writer.WriteNumber("maxLength", 251);
			writer.WriteString("pattern", ToolLaunchPaths.ShortcutNamePattern);
			writer.WriteString("description", "Optional shortcut name beneath Programs/Unreal Toolbox.");
			writer.WriteEndObject();
			WriteBooleanProperty(writer, "startup", "Allows explicit enablement at sign-in. Installation and updates never enable startup.");
			writer.WriteEndObject();
			writer.WriteEndObject();
		}

		static void WriteInstalledVersionProperty(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("installedVersion");
			writer.WriteString("description", "Optional declaration for reading the version of an externally updated installation.");
			writer.WriteString("$ref", "#/$defs/installedVersion");
			writer.WriteEndObject();
		}

		static void WriteInstallerProperty(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("installer");
			writer.WriteString("description", "Optional Windows Installer package declaration for this tool.");
			writer.WriteString("$ref", "#/$defs/installer");
			writer.WriteEndObject();
		}

		static void WriteInstallerDependencies(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("dependentSchemas");
			writer.WriteStartObject("installer");
			writer.WriteStartArray("required");
			writer.WriteStringValue("runCommand");
			writer.WriteEndArray();
			writer.WriteStartObject("not");
			writer.WriteStartArray("anyOf");
			foreach (string command in new[] { "installCommand", "updateCommand", "uninstallCommand", "postInstallCommand", "launchers" })
			{
				writer.WriteStartObject();
				writer.WriteStartArray("required");
				writer.WriteStringValue(command);
				writer.WriteEndArray();
				writer.WriteEndObject();
			}
			writer.WriteEndArray();
			writer.WriteEndObject();
			writer.WriteStartObject("if");
			writer.WriteStartObject("properties");
			writer.WriteStartObject("installer");
			writer.WriteStartArray("anyOf");
			writer.WriteStartObject();
			writer.WriteStartArray("required");
			writer.WriteStringValue("installHandoff");
			writer.WriteEndArray();
			writer.WriteEndObject();
			writer.WriteStartObject();
			writer.WriteStartArray("required");
			writer.WriteStringValue("requiresToolbox");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("requiresToolbox");
			writer.WriteBoolean("const", true);
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndArray();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteStartObject("then");
			writer.WriteStartArray("required");
			writer.WriteStringValue("manualInstall");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			foreach (string flag in new[] { "manualInstall", "requiresElevation", "hidden" })
			{
				writer.WriteStartObject(flag);
				writer.WriteBoolean("const", flag == "manualInstall");
				writer.WriteEndObject();
			}
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
		}

		static void WriteRunCommandProperty(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("runCommand");
			writer.WriteString("description", "Command or launch profiles to run when launching the tool. A profile array can include one workspaceTool template alongside plain profiles.");
			writer.WriteStartArray("oneOf");
			writer.WriteStartObject();
			writer.WriteString("$ref", "#/$defs/workspaceToolCommand");
			writer.WriteEndObject();
			writer.WriteStartObject();
			writer.WriteString("type", "array");
			writer.WriteNumber("minItems", 1);
			writer.WriteNumber("maxItems", 1);
			writer.WriteStartObject("items");
			writer.WriteString("$ref", "#/$defs/workspaceToolCommand");
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteStartObject();
			writer.WriteString("type", "array");
			writer.WriteNumber("minItems", 2);
			// Plain launch profiles may sit alongside at most one workspace template, and only the template gets workspace fields
			writer.WriteStartObject("items");
			writer.WritePropertyName("if");
			WriteWorkspaceTemplateCondition(writer);
			writer.WriteStartObject("then");
			writer.WriteString("$ref", "#/$defs/workspaceToolCommand");
			writer.WriteEndObject();
			writer.WriteStartObject("else");
			writer.WriteString("$ref", "#/$defs/launchProfile");
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WritePropertyName("contains");
			WriteWorkspaceTemplateCondition(writer);
			writer.WriteNumber("minContains", 0);
			writer.WriteNumber("maxContains", 1);
			writer.WriteEndObject();
			writer.WriteEndArray();
			writer.WriteEndObject();
		}

		static void WriteWorkspaceTemplateCondition(Utf8JsonWriter writer)
		{
			writer.WriteStartObject();
			writer.WriteStartArray("required");
			writer.WriteStringValue("workspaceTool");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("workspaceTool");
			writer.WriteBoolean("const", true);
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
		}

		static void WriteMenuItemProperty(Utf8JsonWriter writer, string name, string description)
		{
			writer.WriteStartObject(name);
			writer.WriteString("description", description);
			writer.WriteString("$ref", "#/$defs/toolMenuItem");
			writer.WriteEndObject();
		}

		static void WriteToolExtensionsProperty(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("toolExtensions");
			writer.WriteString("description", "Host-extension requirements related to this tool that Toolbox can surface or manage.");
			writer.WriteString("type", "array");
			writer.WriteStartObject("items");
			writer.WriteString("$ref", "#/$defs/toolExtension");
			writer.WriteEndObject();
			writer.WriteEndObject();
		}

		static void WriteToolCommandDefinition(Utf8JsonWriter writer, string name, bool includeProfileName, bool includeWorkspaceTool)
		{
			writer.WriteStartObject(name);
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartObject("properties");
			if (includeProfileName)
			{
				string description = includeWorkspaceTool
					? "Launch profile name displayed in Toolbox. WorkspaceTool templates expand project-context properties in this field."
					: "Launch profile name displayed in Toolbox.";
				WriteStringProperty(writer, "name", description);
				writer.WriteStartObject("launchHelper");
				writer.WriteString("type", "string");
				writer.WriteString("const", "terminal");
				writer.WriteString("description", "Optional launch participant. terminal supplies a Windows console for a native executable. Omission preserves existing launch behavior.");
				writer.WriteEndObject();
			}
			writer.WriteStartObject("fileName");
			writer.WriteString("type", "string");
			writer.WriteNumber("minLength", 1);
			// Match .NET whitespace explicitly because schema regex engines can treat \s as ASCII-only.
			writer.WriteString("pattern", @"[^\u0009-\u000D\u0020\u0085\u00A0\u1680\u2000-\u200A\u2028\u2029\u202F\u205F\u3000]");
			writer.WriteString("description", "Executable to run. Project-context properties are not supported in this field.");
			writer.WriteEndObject();
			writer.WriteStartObject("arguments");
			writer.WriteString("type", "array");
			writer.WriteString("description", includeWorkspaceTool
				? "Command line arguments for the tool. WorkspaceTool templates expand project-context properties in each argument."
				: "Command line arguments for the tool.");
			writer.WriteStartObject("items");
			writer.WriteString("type", "string");
			writer.WriteEndObject();
			writer.WriteEndObject();
			WriteStringProperty(writer, "workingDirectory", includeWorkspaceTool
				? "Working directory for the process. Fully qualified paths are used as provided. Relative paths resolve from the tool installation directory. On Windows, rooted paths that are not fully qualified, such as \\Config, /Config, or C:Config, are rejected. WorkspaceTool templates expand project-context properties in this field."
				: "Working directory for the process. Fully qualified paths are used as provided. Relative paths resolve from the tool installation directory. On Windows, rooted paths that are not fully qualified, such as \\Config, /Config, or C:Config, are rejected.");
			if (includeWorkspaceTool)
			{
				WriteBooleanProperty(writer, "workspaceTool", "Whether Toolbox should generate launch profiles from discovered project contexts.");
				writer.WriteStartObject("requiredProjectPaths");
				writer.WriteString("type", "array");
				writer.WriteString("description", "Relative paths that must exist beneath the project directory for Toolbox to generate a workspace profile. Every path is required, may identify a file or directory, and uses forward slashes between segments. Rooted paths and parent-directory segments are not supported.");
				writer.WriteStartObject("items");
				writer.WriteString("type", "string");
				writer.WriteNumber("minLength", 1);
				writer.WriteString("pattern", @"^(?![A-Za-z]:)(?!/)(?!.*\\)(?!.*(?:^|/)\.\.[ .]*(?:/|$))(?=.*\S).+$");
				writer.WriteEndObject();
				writer.WriteEndObject();
			}
			writer.WriteEndObject();
			if (includeWorkspaceTool)
			{
				writer.WriteStartObject("dependentSchemas");
				writer.WriteStartObject("requiredProjectPaths");
				writer.WriteStartArray("required");
				writer.WriteStringValue("workspaceTool");
				writer.WriteEndArray();
				writer.WriteStartObject("properties");
				writer.WriteStartObject("workspaceTool");
				writer.WriteBoolean("const", true);
				writer.WriteEndObject();
				writer.WriteEndObject();
				writer.WriteEndObject();
				writer.WriteEndObject();
			}
			writer.WriteEndObject();
		}

		static void WriteInstallerDefinition(Utf8JsonWriter writer)
		{
			const string MsiCodePattern = @"^(?!\{?0{8}-0{4}-0{4}-0{4}-0{12}\}?(?![\s\S]))(?:[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}|\{[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}\})(?![\s\S])";
			writer.WriteStartObject("installer");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartArray("required");
			writer.WriteStringValue("type");
			writer.WriteStringValue("path");
			writer.WriteStringValue("productCode");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("type");
			writer.WriteString("const", "msi");
			writer.WriteString("description", "Installer type.");
			writer.WriteEndObject();
			writer.WriteStartObject("path");
			writer.WriteString("type", "string");
			writer.WriteString("pattern", @"^(?!/)(?!.*:)(?!.*\\)(?!.*(?:^|/)\.\.[ .]*(?:/|(?![\s\S])))(?=.*\S).*\.msi(?![\s\S])");
			writer.WriteString("description", "Contained relative path to the installer package, using forward slashes and a lowercase .msi extension.");
			writer.WriteEndObject();
			writer.WriteStartObject("productCode");
			writer.WriteString("type", "string");
			writer.WriteString("pattern", MsiCodePattern);
			writer.WriteString("description", "Windows Installer product code in D or braced B GUID format.");
			writer.WriteEndObject();
			writer.WriteStartObject("upgradeCode");
			writer.WriteString("type", "string");
			writer.WriteString("pattern", MsiCodePattern);
			writer.WriteString("description", "Optional Windows Installer upgrade code in D or braced B GUID format.");
			writer.WriteEndObject();
			writer.WriteStartObject("requiresToolbox");
			writer.WriteString("type", "boolean");
			writer.WriteString("description", "Requires Toolbox-owned per-user MSI execution and application admission. Requires manualInstall=true, requiresElevation=false, hidden=false and no installHandoff.");
			writer.WriteEndObject();
			writer.WriteStartObject("nativeRepair");
			writer.WriteString("type", "boolean");
			writer.WriteString("description", "Allows native MSI Repair without the install handoff. Enable only when the MSI can safely repair the application without that helper.");
			writer.WriteEndObject();
			writer.WriteStartObject("installHandoffProbe");
			writer.WriteString("type", "boolean");
			writer.WriteString("description", "Skip the helper when the MSI upgrade family is installed. Otherwise run installHandoff with --toolbox-probe: exit 0 selects native MSI, exit 10 selects migration, and other results stop installation. The MSI must safely install and update without the helper when the family is registered or the probe returns 0. The probe must be read-only, must not wait for user input and must complete within 30 seconds. On failure, write the reason to standard output for the Toolbox log. Cancellation or timeout stops detection before any installer starts. Requires installHandoff and upgradeCode. Retained incomplete handoffs always resume through the helper.");
			writer.WriteEndObject();
			writer.WriteStartObject("installHandoff");
			writer.WriteString("type", "string");
			writer.WriteString("pattern", @"^(?!/)(?!.*:)(?!.*\\)(?!.*(?:^|/)\.\.[ .]*(?:/|(?![\s\S])))(?=.*\S).*\.exe(?![\s\S])");
			writer.WriteString("description", "Contained executable implementing the resumable Toolbox MSI install handoff. Requires manualInstall=true, requiresElevation=false and hidden=false.");
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteStartObject("if");
			writer.WriteStartArray("required");
			writer.WriteStringValue("installHandoffProbe");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("installHandoffProbe");
			writer.WriteBoolean("const", true);
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteStartObject("then");
			writer.WriteStartArray("required");
			writer.WriteStringValue("installHandoff");
			writer.WriteStringValue("upgradeCode");
			writer.WriteEndArray();
			writer.WriteEndObject();
			writer.WriteStartObject("not");
			writer.WriteStartArray("required");
			writer.WriteStringValue("installHandoff");
			writer.WriteStringValue("requiresToolbox");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("requiresToolbox");
			writer.WriteBoolean("const", true);
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
		}

		static void WriteInstalledVersionDefinition(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("installedVersion");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartObject("properties");
			writer.WriteStartObject("windowsFileVersionPath");
			writer.WriteString("type", "string");
			writer.WriteNumber("minLength", 1);
			writer.WriteString("description", "Absolute or environment-expanded path to a Windows executable, or a bare executable name, whose file version represents the installed tool version.");
			writer.WriteEndObject();
			writer.WriteStartObject("windowsProductVersionPath");
			writer.WriteString("type", "string");
			writer.WriteNumber("minLength", 1);
			writer.WriteString("description", "Absolute or environment-expanded path to a Windows executable, or a bare executable name, whose product version represents the installed tool version. Ignores the +build metadata suffix and preserves prerelease labels.");
			writer.WriteEndObject();
			writer.WriteStartObject("windowsMsiProductVersion");
			writer.WriteString("type", "boolean");
			writer.WriteString("description", "Whether the Windows Installer ProductVersion represents the installed tool version.");
			writer.WriteEndObject();
			writer.WriteStartObject("windowsArpDisplayVersion");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartArray("required");
			writer.WriteStringValue("hive");
			writer.WriteStringValue("view");
			writer.WriteStringValue("key");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			WriteEnumProperty(writer, "hive", "Registry hive.", new[] { "currentUser", "localMachine" });
			WriteEnumProperty(writer, "view", "Registry view.", new[] { "registry32", "registry64" });
			WriteStringProperty(writer, "key", "Registry key.");
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteStartArray("oneOf");
			writer.WriteStartObject();
			writer.WriteStartArray("required");
			writer.WriteStringValue("windowsFileVersionPath");
			writer.WriteEndArray();
			WriteInstalledVersionAuthorityExclusions(writer, "windowsMsiProductVersion", "windowsArpDisplayVersion", "windowsProductVersionPath");
			writer.WriteEndObject();
			writer.WriteStartObject();
			writer.WriteStartArray("required");
			writer.WriteStringValue("windowsMsiProductVersion");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			writer.WriteStartObject("windowsMsiProductVersion");
			writer.WriteBoolean("const", true);
			writer.WriteEndObject();
			writer.WriteEndObject();
			WriteInstalledVersionAuthorityExclusions(writer, "windowsFileVersionPath", "windowsArpDisplayVersion", "windowsProductVersionPath");
			writer.WriteEndObject();
			writer.WriteStartObject();
			writer.WriteStartArray("required");
			writer.WriteStringValue("windowsArpDisplayVersion");
			writer.WriteEndArray();
			WriteInstalledVersionAuthorityExclusions(writer, "windowsFileVersionPath", "windowsMsiProductVersion", "windowsProductVersionPath");
			writer.WriteEndObject();
			writer.WriteStartObject();
			writer.WriteStartArray("required");
			writer.WriteStringValue("windowsProductVersionPath");
			writer.WriteEndArray();
			WriteInstalledVersionAuthorityExclusions(writer, "windowsFileVersionPath", "windowsMsiProductVersion", "windowsArpDisplayVersion");
			writer.WriteEndObject();
			writer.WriteEndArray();
			writer.WriteEndObject();
		}

		static void WriteInstalledVersionAuthorityExclusions(Utf8JsonWriter writer, params string[] authorities)
		{
			writer.WriteStartObject("not");
			writer.WriteStartArray("anyOf");
			foreach (string authority in authorities)
			{
				writer.WriteStartObject();
				writer.WriteStartArray("required");
				writer.WriteStringValue(authority);
				writer.WriteEndArray();
				writer.WriteEndObject();
			}
			writer.WriteEndArray();
			writer.WriteEndObject();
		}

		static void WriteToolMenuItemDefinition(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("toolMenuItem");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartObject("properties");
			WriteStringOrNullProperty(writer, "label", "Text to display for the menu item. Use null or hyphens to create a separator.");
			WriteToolCommandProperty(writer, "command", "Command to run when the menu item is clicked.");
			writer.WriteStartObject("children");
			writer.WriteString("description", "Child menu items.");
			writer.WriteString("type", "array");
			writer.WriteStartObject("items");
			writer.WriteString("$ref", "#/$defs/toolMenuItem");
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
		}

		static void WriteToolExtensionDefinition(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("toolExtension");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartArray("required");
			writer.WriteStringValue("host");
			writer.WriteStringValue("kind");
			writer.WriteStringValue("id");
			writer.WriteEndArray();
			writer.WriteStartObject("properties");
			WriteStringProperty(writer, "host", "External host or runtime for this extension. Host values are resolved from the active Toolbox deployment configuration.");
			WriteStringProperty(writer, "kind", "Extension kind within the host. Kind values are resolved by the configured host adapter.");
			WriteStringProperty(writer, "id", "Stable extension identity within the host and kind.");
			WriteStringProperty(writer, "displayName", "Human-readable extension name.");
			WriteStringProperty(writer, "description", "Description displayed in the Tool Extensions view.");
			WriteStringProperty(writer, "icon", "Relative path to an image displayed for this extension.");
			WriteEnumProperty(writer, "policy", "Required, recommended, or optional.", new[] { "optional", "recommended", "required" });
			WriteEnumProperty(writer, "management", "Toolbox ownership level for this extension.", new[] { "informational", "guide", "install" });
			WriteStringProperty(writer, "version", "Expected extension version, if known.");
			WriteStringProperty(writer, "profile", "Host-specific profile or scope, if applicable.");
			WriteStringDictionaryProperty(writer, "parameters", "Host-specific string parameters for configured adapters.");
			WriteStringProperty(writer, "sourcePath", "Relative path to a packaged extension artifact, if applicable.");
			WriteStringProperty(writer, "setupUrl", "Optional setup guidance URL.");
			WriteStringProperty(writer, "supportUrl", "Optional support URL.");
			writer.WriteEndObject();
			writer.WriteEndObject();
		}

		static void WriteStringDictionaryProperty(Utf8JsonWriter writer, string name, string description)
		{
			writer.WriteStartObject(name);
			writer.WriteString("type", "object");
			writer.WriteString("description", description);
			writer.WriteStartObject("propertyNames");
			writer.WriteString("pattern", "^[A-Za-z0-9_]+$");
			writer.WriteEndObject();
			writer.WriteStartObject("additionalProperties");
			writer.WriteString("type", "string");
			writer.WriteEndObject();
			writer.WriteEndObject();
		}

		static void WriteEnumProperty(Utf8JsonWriter writer, string name, string description, IReadOnlyList<string> values)
		{
			writer.WriteStartObject(name);
			writer.WriteString("type", "string");
			writer.WriteString("description", description);
			writer.WriteStartArray("enum");
			foreach (string value in values)
			{
				writer.WriteStringValue(value);
			}
			writer.WriteEndArray();
			writer.WriteEndObject();
		}

		static void WriteStringOrNullProperty(Utf8JsonWriter writer, string name, string description)
		{
			writer.WriteStartObject(name);
			writer.WriteStartArray("type");
			writer.WriteStringValue("string");
			writer.WriteStringValue("null");
			writer.WriteEndArray();
			writer.WriteString("description", description);
			writer.WriteEndObject();
		}
	}
}
