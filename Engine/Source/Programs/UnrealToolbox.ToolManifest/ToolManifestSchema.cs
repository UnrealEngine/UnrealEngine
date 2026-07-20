// Copyright Epic Games, Inc. All Rights Reserved.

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
		{
			if (file.Directory != null)
			{
				DirectoryReference.CreateDirectory(file.Directory);
			}
			using FileStream stream = FileReference.Open(file, FileMode.Create);
			Write(stream);
		}

		/// <summary>
		/// Writes the schema to a stream.
		/// </summary>
		public static void Write(Stream stream)
		{
			using Utf8JsonWriter writer = new Utf8JsonWriter(stream, new JsonWriterOptions { Indented = true });
			writer.WriteStartObject();
			writer.WriteString("$schema", "https://json-schema.org/draft/2020-12/schema");
			writer.WriteString("$id", "https://epicgames.com/unreal-toolbox/Toolbox.schema.json");
			writer.WriteString("title", "UnrealToolbox tool manifest");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);

			writer.WriteStartObject("properties");
			WriteMenuItemProperty(writer, "popupMenu", "Popup menu item for the tool.");
			WriteBooleanProperty(writer, "manualInstall", "Whether the install or uninstall for this tool needs to be triggered manually.");
			WriteBooleanProperty(writer, "requiresElevation", "Whether the install or uninstall for this tool needs administrator or root privileges.");
			WriteBooleanProperty(writer, "hidden", "Whether the install or uninstall process window should be hidden.");
			WriteStringProperty(writer, "icon", "Relative path to an image displayed for this tool in the catalog UI.");
			WriteToolCommandProperty(writer, "installCommand", "Command to run when installing.");
			WriteToolCommandProperty(writer, "uninstallCommand", "Command to run when uninstalling.");
			WriteToolCommandProperty(writer, "runCommand", "Command to run when launching the tool.");
			WriteToolExtensionsProperty(writer);
			writer.WriteEndObject();

			writer.WriteStartObject("$defs");
			WriteToolCommandDefinition(writer);
			WriteToolMenuItemDefinition(writer);
			WriteToolExtensionDefinition(writer);
			writer.WriteEndObject();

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

		static void WriteToolCommandDefinition(Utf8JsonWriter writer)
		{
			writer.WriteStartObject("toolCommand");
			writer.WriteString("type", "object");
			writer.WriteBoolean("additionalProperties", false);
			writer.WriteStartObject("properties");
			WriteStringProperty(writer, "fileName", "Executable to run.");
			writer.WriteStartObject("arguments");
			writer.WriteString("type", "array");
			writer.WriteString("description", "Command line arguments for the tool.");
			writer.WriteStartObject("items");
			writer.WriteString("type", "string");
			writer.WriteEndObject();
			writer.WriteEndObject();
			writer.WriteEndObject();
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
