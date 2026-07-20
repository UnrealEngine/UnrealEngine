// Copyright Epic Games, Inc. All Rights Reserved.

using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool.GenerateDocumentation;

internal static class XmlConfigDocumentation
{
	/// <summary>
	/// Generates documentation files for the available settings, by merging the XML documentation from the compiler.
	/// </summary>
	/// <param name="outputFile">The documentation file to write</param>
	/// <param name="logger">Logger for output</param>
	public static void WriteDocumentation(FileReference outputFile, ILogger logger)
	{
		// Find all the configurable types
		List<Type> configTypes = XmlConfig.FindConfigurableTypes();

		// Find all the configurable fields from the given types
		Dictionary<string, Dictionary<string, XmlConfigData.TargetMember>> categoryToFields = [];
		XmlConfig.FindConfigurableFields(configTypes, categoryToFields);
		categoryToFields = categoryToFields
			.Where(x => x.Value.Count > 0)
			.ToDictionary(x => x.Key, x => x.Value);

		// Get the path to the XML documentation
		FileReference inputDocumentationFile = new FileReference(typeof(UnrealBuildTool).Assembly.Location).ChangeExtension(".xml");
		if (!FileReference.Exists(inputDocumentationFile))
		{
			throw new BuildLogEventException("Generated assembly documentation not found at {0}.", inputDocumentationFile);
		}

		// Read the documentation
		XmlDocument inputDocumentation = new();
		inputDocumentation.Load(inputDocumentationFile.FullName);

		// Make sure we can write to the output file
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
			WriteDocumentationUdn(outputFile, inputDocumentation, categoryToFields, logger);
		}
		else if (outputFile.HasExtension(".html"))
		{
			WriteDocumentationHtml(outputFile, inputDocumentation, categoryToFields, logger);
		}
		else
		{
			throw new BuildLogEventException("Unable to detect format from extension of output file ({0})", outputFile);
		}

		// Success!
		logger.LogInformation("Written documentation to {OutputFile}.", outputFile);
	}

	/// <summary>
	/// Writes out documentation in UDN format
	/// </summary>
	/// <param name="outputFile">The output file</param>
	/// <param name="inputDocumentation">The XML documentation for this assembly</param>
	/// <param name="categoryToFields">Map of string to types to fields</param>
	/// <param name="logger">Logger for output</param>
	private static void WriteDocumentationUdn(
		FileReference outputFile,
		XmlDocument inputDocumentation,
		Dictionary<string, Dictionary<string, XmlConfigData.TargetMember>> categoryToFields,
		ILogger logger)
	{
		using StreamWriter writer = new StreamWriter(outputFile.FullName);
		writer.WriteLine("Availability: NoPublish");
		writer.WriteLine("Title: Build Configuration Properties Page");
		writer.WriteLine("Crumbs:");
		writer.WriteLine("Description: This is a procedurally generated markdown page.");
		writer.WriteLine("Version: {0}.{1}", ReadOnlyBuildVersion.Current.MajorVersion, ReadOnlyBuildVersion.Current.MinorVersion);
		writer.WriteLine("");

		foreach (KeyValuePair<string, Dictionary<string, XmlConfigData.TargetMember>> categoryPair in categoryToFields)
		{
			string categoryName = categoryPair.Key;
			writer.WriteLine("### {0}", categoryName);
			writer.WriteLine();

			Dictionary<string, XmlConfigData.TargetMember> fields = categoryPair.Value;
			foreach (KeyValuePair<string, XmlConfigData.TargetMember> fieldPair in fields)
			{
				// Get the XML comment for this field
				if (!RulesDocumentation.TryGetXmlComment(inputDocumentation, fieldPair.Value.MemberInfo, logger, out List<string>? lines) || lines.Count == 0)
				{
					continue;
				}

				// Write the result to the .udn file
				writer.WriteLine("$ {0} : {1}", fieldPair.Key, lines[0]);
				for (int idx = 1; idx < lines.Count; idx++)
				{
					if (lines[idx].StartsWith("*", StringComparison.OrdinalIgnoreCase) || lines[idx].StartsWith("-", StringComparison.OrdinalIgnoreCase))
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
		}
	}

	/// <summary>
	/// Writes out documentation in HTML format
	/// </summary>
	/// <param name="outputFile">The output file</param>
	/// <param name="inputDocumentation">The XML documentation for this assembly</param>
	/// <param name="categoryToFields">Map of string to types to fields</param>
	/// <param name="logger">Logger for output</param>
	private static void WriteDocumentationHtml(
		FileReference outputFile,
		XmlDocument inputDocumentation,
		Dictionary<string, Dictionary<string, XmlConfigData.TargetMember>> categoryToFields,
		ILogger logger)
	{
		using StreamWriter writer = new StreamWriter(outputFile.FullName);
		writer.WriteLine("<html>");
		writer.WriteLine("  <body>");
		writer.WriteLine("  <h2>BuildConfiguration Properties</h2>");
		foreach (KeyValuePair<string, Dictionary<string, XmlConfigData.TargetMember>> categoryPair in categoryToFields)
		{
			string categoryName = categoryPair.Key;
			writer.WriteLine("    <h3>{0}</h3>", categoryName);
			writer.WriteLine("    <dl>");

			Dictionary<string, XmlConfigData.TargetMember> fields = categoryPair.Value;
			foreach (KeyValuePair<string, XmlConfigData.TargetMember> fieldPair in fields)
			{
				// Get the XML comment for this field
				if (!RulesDocumentation.TryGetXmlComment(inputDocumentation, fieldPair.Value.MemberInfo, logger, out List<string>? lines) || lines.Count == 0)
				{
					continue;
				}

				// Write the result to the .udn file
				writer.WriteLine("      <dt>{0}</dt>", fieldPair.Key);

				if (lines.Count == 1)
				{
					writer.WriteLine("      <dd>{0}</dd>", lines[0]);
				}
				else
				{
					writer.WriteLine("      <dd>");
					for (int idx = 0; idx < lines.Count; idx++)
					{
						if (lines[idx].StartsWith("*", StringComparison.OrdinalIgnoreCase) || lines[idx].StartsWith("-", StringComparison.OrdinalIgnoreCase))
						{
							writer.WriteLine("        <ul>");
							for (; idx < lines.Count && (lines[idx].StartsWith("*", StringComparison.OrdinalIgnoreCase) || lines[idx].StartsWith("-", StringComparison.OrdinalIgnoreCase)); idx++)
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

			writer.WriteLine("    </dl>");
		}
		writer.WriteLine("  </body>");
		writer.WriteLine("</html>");
	}
}