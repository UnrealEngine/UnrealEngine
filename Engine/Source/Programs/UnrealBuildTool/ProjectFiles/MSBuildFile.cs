// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Globalization;
using System.Text;
using System.Xml;
using Microsoft.Build.Construction;
using Microsoft.Build.Evaluation;
using Microsoft.Build.Exceptions;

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
	/// Parses the text of a file. Unless its whitespace is kept, <see cref="Save"/> indents the file like a created one.
	/// </summary>
	/// <param name="text">The text, with an XML declaration and a Project element</param>
	/// <param name="preserveFormatting">Whether the whitespace of the text is kept</param>
	/// <returns>The root element of the file</returns>
	public static ProjectRootElement Parse(string text, bool preserveFormatting = false)
	{
		using StringReader stringReader = new(text);
		// As when MSBuild loads a file to edit it, the kept whitespace keeps its line breaks, which XmlReader.Create would normalize
		using XmlReader xmlReader = preserveFormatting ? new XmlTextReader(stringReader) { DtdProcessing = DtdProcessing.Prohibit } : XmlReader.Create(stringReader);
		return ProjectRootElement.Create(xmlReader, s_projectCollection, preserveFormatting);
	}

	/// <summary>
	/// Gets the text of a file
	/// </summary>
	/// <param name="root">The root element of the file</param>
	/// <returns>The text, which ends with a line break after any whitespace that a root parsed with its whitespace kept has after its Project element</returns>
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
	/// <param name="condition">Value of the Condition attribute, or null for none. It is written before the label.</param>
	/// <returns>The import group</returns>
	public static ProjectImportGroupElement AppendImportGroup(ProjectRootElement root, string? label = null, string? condition = null)
	{
		ProjectImportGroupElement group = root.CreateImportGroupElement();
		root.AppendChild(group);
		SetConditionAndLabel(group, condition, label);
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
	/// <param name="label">Value of the Label attribute, or null for none</param>
	/// <returns>The item group</returns>
	public static ProjectItemGroupElement AppendItemGroup(ProjectRootElement root, string? label = null)
	{
		ProjectItemGroupElement group = root.CreateItemGroupElement();
		root.AppendChild(group);
		SetConditionAndLabel(group, null, label);
		return group;
	}

	/// <summary>
	/// Appends an item definition group to a file
	/// </summary>
	/// <param name="root">The root element of the file</param>
	/// <param name="condition">Value of the Condition attribute, or null for none</param>
	/// <returns>The item definition group</returns>
	public static ProjectItemDefinitionGroupElement AppendItemDefinitionGroup(ProjectRootElement root, string? condition = null)
	{
		ProjectItemDefinitionGroupElement group = root.CreateItemDefinitionGroupElement();
		root.AppendChild(group);
		SetConditionAndLabel(group, condition, null);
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
	/// Appends a copy of each child of an element to another element, after its children. Comments are not copied.
	/// </summary>
	/// <param name="parent">The element that receives the copies</param>
	/// <param name="source">The element whose children are copied, which may belong to another file</param>
	public static void AppendCopies(ProjectElementContainer parent, ProjectElementContainer source)
	{
		ProjectRootElement root = parent.ContainingProject;
		foreach (ProjectElement child in source.Children)
		{
			ProjectElement copy = child switch
			{
				ProjectPropertyGroupElement => root.CreatePropertyGroupElement(),
				ProjectItemGroupElement => root.CreateItemGroupElement(),
				ProjectItemDefinitionGroupElement => root.CreateItemDefinitionGroupElement(),
				ProjectImportGroupElement => root.CreateImportGroupElement(),
				ProjectImportElement import => root.CreateImportElement(import.Project),
				ProjectTargetElement target => root.CreateTargetElement(target.Name),
				ProjectChooseElement => root.CreateChooseElement(),
				ProjectUsingTaskElement usingTask => root.CreateUsingTaskElement(usingTask.TaskName, NullIfEmpty(usingTask.AssemblyFile), NullIfEmpty(usingTask.AssemblyName)),
				ProjectExtensionsElement => root.CreateProjectExtensionsElement(),
				ProjectSdkElement sdk => root.CreateProjectSdkElement(sdk.Name, sdk.Version),
				ProjectPropertyElement property => root.CreatePropertyElement(property.Name),
				_ => throw new ArgumentException($"Cannot copy a {child.ElementName} element", nameof(source)),
			};
			parent.AppendChild(copy);
			if (copy is ProjectElementContainer container)
			{
				container.DeepCopyFrom((ProjectElementContainer)child);
			}
			else
			{
				copy.CopyFrom(child);
			}
		}
	}

	/// <summary>
	/// Appends the elements of a text fragment, such as the output of a platform project generator, to an element. Comments of the text are not written.
	/// </summary>
	/// <param name="parent">The file, a property group or an import group</param>
	/// <param name="text">Elements that the parent can hold, as XML text without the MSBuild namespace</param>
	/// <param name="origin">Name of the code that wrote the text, for the error message</param>
	/// <exception cref="BuildException">The text is not well-formed XML or holds an element that the parent cannot hold</exception>
	public static void AppendFragment(ProjectElementContainer parent, string text, string origin)
	{
		if (String.IsNullOrWhiteSpace(text))
		{
			return;
		}

		string wrapperName = parent switch
		{
			ProjectRootElement => String.Empty,
			ProjectPropertyGroupElement => "PropertyGroup",
			ProjectImportGroupElement => "ImportGroup",
			_ => throw new ArgumentException($"Cannot append a fragment to a {parent.ElementName} element", nameof(parent)),
		};

		ProjectRootElement fragment;
		try
		{
			fragment = wrapperName.Length == 0 ? Parse($"<Project xmlns=\"{Namespace}\">{text}</Project>") : Parse($"<Project xmlns=\"{Namespace}\"><{wrapperName}>{text}</{wrapperName}></Project>");
		}
		catch (Exception ex) when (ex is XmlException or InvalidProjectFileException)
		{
			throw new BuildException(ex, "Invalid MSBuild text from {0}: {1}", origin, ex.Message);
		}

		AppendCopies(parent, wrapperName.Length == 0 ? fragment : (ProjectElementContainer)fragment.FirstChild);
	}

	/// <summary>
	/// Gets null for an empty string
	/// </summary>
	/// <param name="value">The string</param>
	/// <returns>Null if the string is empty, otherwise the string</returns>
	static string? NullIfEmpty(string value) => value.Length == 0 ? null : value;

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
