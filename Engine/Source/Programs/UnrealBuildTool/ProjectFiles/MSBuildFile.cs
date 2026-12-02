// Copyright Epic Games, Inc. All Rights Reserved.

using System.Globalization;
using System.Text;
using System.Xml;
using Microsoft.Build.Construction;
using Microsoft.Build.Evaluation;

namespace UnrealBuildTool;

/// <summary>
/// Creates, parses and saves generated MSBuild files with the MSBuild construction model. <see cref="MSBuildRegistration.Register"/> must run before the first call.
/// </summary>
internal static class MSBuildFile
{
	/// <summary>
	/// The XML namespace of MSBuild files
	/// </summary>
	public const string Namespace = "http://schemas.microsoft.com/developer/msbuild/2003";

	/// <summary>
	/// Collection of the files
	/// </summary>
	static readonly ProjectCollection s_projectCollection = new();

	/// <summary>
	/// Creates an empty file with a UTF-8 XML declaration and a Project element in the MSBuild namespace
	/// </summary>
	/// <returns>The root element of the file</returns>
	public static ProjectRootElement Create() => ProjectRootElement.Create(s_projectCollection, NewProjectFileOptions.IncludeXmlDeclaration | NewProjectFileOptions.IncludeXmlNamespace);

	/// <summary>
	/// Parses the text of a file. The whitespace of the text is not kept, so <see cref="Save"/> indents the file like a created one.
	/// </summary>
	/// <param name="text">The text, with an XML declaration and a Project element</param>
	/// <returns>The root element of the file</returns>
	public static ProjectRootElement Parse(string text)
	{
		using StringReader stringReader = new(text);
		using XmlReader xmlReader = XmlReader.Create(stringReader);
		return ProjectRootElement.Create(xmlReader, s_projectCollection, preserveFormatting: false);
	}

	/// <summary>
	/// Gets the text of a file
	/// </summary>
	/// <param name="root">The root element of the file</param>
	/// <returns>The text, which ends with a line break</returns>
	public static string Save(ProjectRootElement root)
	{
		using Utf8StringWriter writer = new();
		root.Save(writer);
		return writer.ToString() + Environment.NewLine;
	}

	/// <summary>
	/// Appends a property group to an element
	/// </summary>
	/// <param name="parent">The element</param>
	/// <param name="condition">Value of the Condition attribute, or null for none</param>
	/// <param name="label">Value of the Label attribute, or null for none</param>
	/// <returns>The property group</returns>
	public static ProjectPropertyGroupElement AppendPropertyGroup(ProjectElementContainer parent, string? condition = null, string? label = null)
	{
		ProjectPropertyGroupElement group = parent.ContainingProject.CreatePropertyGroupElement();
		parent.AppendChild(group);
		SetConditionAndLabel(group, condition, label);
		return group;
	}

	/// <summary>
	/// Appends an import group to a file
	/// </summary>
	/// <param name="root">The root element of the file</param>
	/// <param name="label">Value of the Label attribute, or null for none</param>
	/// <returns>The import group</returns>
	public static ProjectImportGroupElement AppendImportGroup(ProjectRootElement root, string? label = null)
	{
		ProjectImportGroupElement group = root.CreateImportGroupElement();
		root.AppendChild(group);
		SetConditionAndLabel(group, null, label);
		return group;
	}

	/// <summary>
	/// Appends an Import element to a file or an import group
	/// </summary>
	/// <param name="parent">The file or the import group</param>
	/// <param name="project">Value of the Project attribute</param>
	/// <param name="condition">Value of the Condition attribute, or null for none</param>
	/// <param name="label">Value of the Label attribute, or null for none</param>
	/// <returns>The Import element</returns>
	public static ProjectImportElement AppendImport(ProjectElementContainer parent, string project, string? condition = null, string? label = null)
	{
		ProjectImportElement import = parent.ContainingProject.CreateImportElement(project);
		parent.AppendChild(import);
		SetConditionAndLabel(import, condition, label);
		return import;
	}

	/// <summary>
	/// Appends an item group to a file
	/// </summary>
	/// <param name="root">The root element of the file</param>
	/// <returns>The item group</returns>
	public static ProjectItemGroupElement AppendItemGroup(ProjectRootElement root)
	{
		ProjectItemGroupElement group = root.CreateItemGroupElement();
		root.AppendChild(group);
		return group;
	}

	/// <summary>
	/// Appends an item to an item group, after the items already in it
	/// </summary>
	/// <param name="group">The item group</param>
	/// <param name="itemType">Type of the item, such as ProjectReference</param>
	/// <param name="include">Value of the Include attribute</param>
	/// <returns>The item</returns>
	public static ProjectItemElement AppendItem(ProjectItemGroupElement group, string itemType, string include)
	{
		ProjectItemElement item = group.ContainingProject.CreateItemElement(itemType, include);
		group.AppendChild(item);
		return item;
	}

	/// <summary>
	/// Appends a target to a file
	/// </summary>
	/// <param name="root">The root element of the file</param>
	/// <param name="name">Name of the target</param>
	/// <returns>The target</returns>
	public static ProjectTargetElement AppendTarget(ProjectRootElement root, string name)
	{
		ProjectTargetElement target = root.CreateTargetElement(name);
		root.AppendChild(target);
		return target;
	}

	/// <summary>
	/// Sets the Condition and then the Label attribute of an element, so that they are written in that order
	/// </summary>
	/// <param name="element">The element</param>
	/// <param name="condition">Value of the Condition attribute, or null for none</param>
	/// <param name="label">Value of the Label attribute, or null for none</param>
	static void SetConditionAndLabel(ProjectElement element, string? condition, string? label)
	{
		if (condition != null)
		{
			element.Condition = condition;
		}
		if (label != null)
		{
			element.Label = label;
		}
	}

	/// <summary>
	/// String writer that reports UTF-8, which the XML declaration names
	/// </summary>
	sealed class Utf8StringWriter() : StringWriter(CultureInfo.InvariantCulture)
	{
		/// <summary>
		/// UTF-8 without a byte order mark
		/// </summary>
		static readonly UTF8Encoding s_encoding = new(false);

		/// <inheritdoc/>
		public override Encoding Encoding => s_encoding;
	}
}
