// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics.CodeAnalysis;
using System.Reflection;
using System.Text.RegularExpressions;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool.GenerateDocumentation;

internal static class RulesDocumentation
{
	public static void WriteDocumentation(Type rulesType, FileReference outputFile, ILogger logger)
	{
		// Get the path to the XML documentation
		FileReference inputDocumentationFile = new FileReference(rulesType.Assembly.Location).ChangeExtension(".xml");
		if (!FileReference.Exists(inputDocumentationFile))
		{
			throw new BuildLogEventException("Generated assembly documentation not found at {DocumentationFile}.", inputDocumentationFile);
		}

		// Read the documentation
		XmlDocument inputDocumentation = new();
		inputDocumentation.Load(inputDocumentationFile.FullName);

		// Filter the settings into read-only and read/write lists
		List<SettingInfo> readOnlySettings = [];
		List<SettingInfo> readWriteSettings = [];

		// First read the fields
		foreach (FieldInfo field in rulesType.GetFields(BindingFlags.Instance | BindingFlags.SetProperty | BindingFlags.Public))
		{
			if (!field.FieldType.IsClass || !field.FieldType.Name.EndsWith("TargetRules", StringComparison.Ordinal))
			{
				if (TryGetXmlComment(inputDocumentation, field, logger, out List<string>? lines))
				{
					SettingInfo setting = new(field.Name, field.FieldType, lines);
					if (field.IsInitOnly)
					{
						readOnlySettings.Add(setting);
					}
					else
					{
						readWriteSettings.Add(setting);
					}
				}
			}
		}

		// ...then read all the properties
		foreach (PropertyInfo property in rulesType.GetProperties(BindingFlags.Instance | BindingFlags.SetProperty | BindingFlags.Public))
		{
			if (!property.PropertyType.IsClass || !property.PropertyType.Name.EndsWith("TargetRules", StringComparison.Ordinal))
			{
				if (TryGetXmlComment(inputDocumentation, property, logger, out List<string>? lines))
				{
					SettingInfo setting = new SettingInfo(property.Name, property.PropertyType, lines);
					if (property.SetMethod == null)
					{
						readOnlySettings.Add(setting);
					}
					else
					{
						readWriteSettings.Add(setting);
					}
				}
			}
		}

		// Make sure the output file is writable
		if (FileReference.Exists(outputFile))
		{
			FileReference.MakeWriteable(outputFile);
		}
		else
		{
			DirectoryReference.CreateDirectory(outputFile.Directory);
		}

		// Generate the documentation file
		if (outputFile.HasExtension(".udn"))
		{
			WriteDocumentationUdn(outputFile, readOnlySettings, readWriteSettings);
		}
		else if (outputFile.HasExtension(".html"))
		{
			WriteDocumentationHtml(outputFile, readOnlySettings, readWriteSettings);
		}
		else
		{
			throw new BuildException("Unable to detect format from extension of output file ({0})", outputFile);
		}

		// Success!
		logger.LogInformation("Written documentation to {OutputFile}.", outputFile);
	}

	static void WriteDocumentationUdn(FileReference outputFile, List<SettingInfo> readOnlySettings, List<SettingInfo> readWriteSettings)
	{
		// Generate the UDN documentation file
		using StreamWriter writer = new StreamWriter(outputFile.FullName);
		writer.WriteLine("Availability: NoPublish");
		writer.WriteLine("Title: Build Configuration Properties Page");
		writer.WriteLine("Crumbs:");
		writer.WriteLine("Description: This is a procedurally generated markdown page.");
		writer.WriteLine("Version: {0}.{1}", ReadOnlyBuildVersion.Current.MajorVersion, ReadOnlyBuildVersion.Current.MinorVersion);
		writer.WriteLine("");
		if (readOnlySettings.Count > 0)
		{
			writer.WriteLine("### Read-Only Properties");
			writer.WriteLine();
			foreach (SettingInfo field in readOnlySettings)
			{
				WriteFieldUdn(field, writer);
			}
			writer.WriteLine();
		}
		if (readWriteSettings.Count > 0)
		{
			writer.WriteLine("### Read/Write Properties");
			foreach (SettingInfo field in readWriteSettings)
			{
				WriteFieldUdn(field, writer);
			}
			writer.WriteLine("");
		}
	}

	/// <summary>
	/// Gets the XML comment for a particular field
	/// </summary>
	/// <param name="documentation">The XML documentation</param>
	/// <param name="field">The member to search for</param>
	/// <param name="logger">Logger for output</param>
	/// <param name="lines">Receives the description for the requested field</param>
	/// <returns>True if a comment was found for the field</returns>
	private static bool TryGetXmlComment(XmlDocument documentation, FieldInfo field, ILogger logger, [NotNullWhen(true)] out List<string>? lines)
	{
		return TryGetXmlComment(documentation, $"F:{field.DeclaringType}.{field.Name}", logger, out lines);
	}

	/// <summary>
	/// Gets the XML comment for a particular field
	/// </summary>
	/// <param name="documentation">The XML documentation</param>
	/// <param name="property">The member to search for</param>
	/// <param name="logger">Logger for output</param>
	/// <param name="lines">Receives the description for the requested field</param>
	/// <returns>True if a comment was found for the field</returns>
	private static bool TryGetXmlComment(XmlDocument documentation, PropertyInfo property, ILogger logger, [NotNullWhen(true)] out List<string>? lines)
	{
		return TryGetXmlComment(documentation, $"P:{property.DeclaringType}.{property.Name}", logger, out lines);
	}

	/// <summary>
	/// Gets the XML comment for a particular field
	/// </summary>
	/// <param name="documentation">The XML documentation</param>
	/// <param name="member">The member to search for (field or property)</param>
	/// <param name="logger">Logger for output</param>
	/// <param name="lines">Receives the description for the requested member</param>
	/// <returns>True if a comment was found for the member</returns>
	public static bool TryGetXmlComment(XmlDocument documentation, MemberInfo member, ILogger logger, [NotNullWhen(true)] out List<string>? lines)
	{
		switch (member)
		{
			case FieldInfo info:
				return TryGetXmlComment(documentation, info, logger, out lines);
			case PropertyInfo propertyInfo:
				return TryGetXmlComment(documentation, propertyInfo, logger, out lines);
			default:
				lines = null;
				return false;
		}
	}

	/// <summary>
	/// Gets the XML comment for a particular field
	/// </summary>
	/// <param name="documentation">The XML documentation</param>
	/// <param name="memberName">The member to search for</param>
	/// <param name="logger">Logger for output</param>
	/// <param name="lines">Receives the description for the requested field</param>
	/// <returns>True if a comment was found for the field</returns>
	private static bool TryGetXmlComment(XmlDocument documentation, string memberName, ILogger logger, [NotNullWhen(true)] out List<string>? lines)
	{
		HashSet<string> visitedProperties = new HashSet<string>(StringComparer.Ordinal);

		bool exclude = false;

		XmlNode? node;
		for (; ; )
		{
			// Nested types are delineated with '+' in Type.FullName, but generated Documentation.xml uses '.' in all cases
			string xmlMemberName = memberName.Replace('+', '.');

			node = documentation.SelectSingleNode($"//member[@name='{xmlMemberName}']/exclude");
			if (node != null)
			{
				exclude = true;
				break;
			}

			node = documentation.SelectSingleNode($"//member[@name='{xmlMemberName}']/summary");
			if (node != null)
			{
				break;
			}

			XmlNode? inheritNode = documentation.SelectSingleNode($"//member[@name='{xmlMemberName}']/inheritdoc/@cref");
			if (inheritNode == null || !visitedProperties.Add(inheritNode.InnerText))
			{
				break;
			}

			memberName = inheritNode.InnerText;
		}

		if (node != null && !exclude)
		{
			// Reflow the comments into paragraphs, assuming that each paragraph will be separated by a blank line
			List<string> newLines = [.. node.InnerText.Trim().Split('\n').Select(x => x.Trim())];
			for (int idx = newLines.Count - 1; idx > 0; idx--)
			{
				if (newLines[idx - 1].Length > 0 && !newLines[idx].StartsWith("*", StringComparison.Ordinal) && !newLines[idx].StartsWith("-", StringComparison.Ordinal))
				{
					newLines[idx - 1] += " " + newLines[idx];
					newLines.RemoveAt(idx);
				}
			}

			if (newLines.Count > 0)
			{
				lines = newLines;
				return true;
			}
		}

		if (!exclude)
		{
			logger.LogWarning("Missing XML comment for {Member}", Regex.Replace(memberName, @"^[A-Z]:", ""));
		}
		lines = null;
		return false;
	}

	static void WriteFieldUdn(SettingInfo field, TextWriter writer)
	{
		// Write the values of the enum
		/*				if(Field.FieldType.IsEnum)
						{
							Lines.Add("Valid values are:");
							foreach(string Value in Enum.GetNames(Field.FieldType))
							{
								Lines.Add(String.Format("* {0}.{1}", Field.FieldType.Name, Value));
							}
						}
		*/

		List<string> lines = field.Description;

		// Write the result to the .udn file
		writer.WriteLine("$ {0} ({1}): {2}", field.Name, GetPrettyTypeName(field.Type), lines[0]);
		for (int idx = 1; idx < lines.Count; idx++)
		{
			if (lines[idx].StartsWith("*", StringComparison.Ordinal) || lines[idx].StartsWith("-", StringComparison.Ordinal))
			{
				writer.WriteLine("        * {0}", lines[idx].Substring(1).TrimStart());
			}
			else
			{
				writer.WriteLine("    * {0}", lines[idx]);
			}
		}
		writer.WriteLine();
	}

	static void WriteDocumentationHtml(FileReference outputFile, List<SettingInfo> readOnlySettings, List<SettingInfo> readWriteSettings)
	{
		using StreamWriter writer = new StreamWriter(outputFile.FullName);
		writer.WriteLine("<html>");
		writer.WriteLine("  <body>");
		if (readOnlySettings.Count > 0)
		{
			writer.WriteLine("    <h2>Read-Only Properties</h2>");
			writer.WriteLine("    <dl>");
			foreach (SettingInfo setting in readOnlySettings)
			{
				WriteFieldHtml(setting, writer);
			}
			writer.WriteLine("    </dl>");
		}
		if (readWriteSettings.Count > 0)
		{
			writer.WriteLine("    <h2>Read/Write Properties</h2>");
			writer.WriteLine("    <dl>");
			foreach (SettingInfo setting in readWriteSettings)
			{
				WriteFieldHtml(setting, writer);
			}
			writer.WriteLine("    </dl>");
		}
		writer.WriteLine("  </body>");
		writer.WriteLine("</html>");
	}

	static void WriteFieldHtml(SettingInfo setting, TextWriter writer)
	{

		// Write the values of the enum
		/*				if(Field.FieldType.IsEnum)
						{
							Lines.Add("Valid values are:");
							foreach(string Value in Enum.GetNames(Field.FieldType))
							{
								Lines.Add(String.Format("* {0}.{1}", Field.FieldType.Name, Value));
							}
						}
		*/
		// Write the result to the HTML file
		List<string> lines = setting.Description;
		if (lines.Count > 0)
		{
			writer.WriteLine("      <dt>{0} ({1})</dt>", setting.Name, GetPrettyTypeName(setting.Type));

			if (lines.Count == 1)
			{
				writer.WriteLine("      <dd>{0}</dd>", lines[0]);
			}
			else
			{
				writer.WriteLine("      <dd>");
				for (int idx = 0; idx < lines.Count; idx++)
				{
					if (lines[idx].StartsWith("*", StringComparison.Ordinal) || lines[idx].StartsWith("-", StringComparison.Ordinal))
					{
						writer.WriteLine("        <ul>");
						for (; idx < lines.Count && (lines[idx].StartsWith("*", StringComparison.Ordinal) || lines[idx].StartsWith("-", StringComparison.Ordinal)); idx++)
						{
							writer.WriteLine("          <li>{0}</li>", lines[idx].Substring(1).TrimStart());
						}
						writer.WriteLine("        </ul>");
					}
					else
					{
						writer.WriteLine("        {0}", lines[idx]);
					}
				}
				writer.WriteLine("      </dd>");
			}
		}
	}

	private static string GetPrettyTypeName(Type fieldType)
	{
		if (fieldType.IsGenericType)
		{
			string typeWithoutGeneric = fieldType.Name.Substring(0, fieldType.Name.IndexOf('`', StringComparison.Ordinal));
			string genericParams = String.Join(", ", fieldType.GenericTypeArguments.Select(GetPrettyTypeName));
			return $"{typeWithoutGeneric}&lt;{genericParams}&gt;";
		}
		else
		{
			return fieldType.Name;
		}
	}
}
