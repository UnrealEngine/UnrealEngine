// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using Microsoft.Build.Construction;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for creating, parsing and saving generated MSBuild files
/// </summary>
[TestClass]
public class MSBuildFileTests
{
	/// <summary>
	/// Checks that a property value is XML-escaped but not MSBuild-escaped
	/// </summary>
	[TestMethod]
	public void PropertyValueIsXmlEscapedButNotMSBuildEscaped()
	{
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendPropertyGroup(root).AddProperty("Value", "$(A);@(B);%(C);%3B'*?\"&<>");
		Assert.AreEqual(GetProjectText("  <PropertyGroup>", "    <Value>$(A);@(B);%(C);%3B'*?\"&amp;&lt;&gt;</Value>", "  </PropertyGroup>"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that the attributes of property groups and imports are written in the order Condition, Label after the Project attribute of an import
	/// </summary>
	[TestMethod]
	public void ConditionIsWrittenBeforeLabel()
	{
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendPropertyGroup(root, "'$(A)'=='B'", "Configuration");
		MSBuildFile.AppendImport(MSBuildFile.AppendImportGroup(root, "PropertySheets"), "A.props", "exists('A.props')", "LocalAppDataPlatform");
		Assert.AreEqual(GetProjectText(
			"  <PropertyGroup Condition=\"'$(A)'=='B'\" Label=\"Configuration\" />",
			"  <ImportGroup Label=\"PropertySheets\">",
			"    <Import Project=\"A.props\" Condition=\"exists('A.props')\" Label=\"LocalAppDataPlatform\" />",
			"  </ImportGroup>"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that a parsed file is saved with the indentation, line breaks, quotes and self-closing elements of a created file, whatever the whitespace and quotes of its text
	/// </summary>
	[TestMethod]
	public void ParsedFileIsIndentedLikeCreatedFile()
	{
		string expected = GetProjectText("  <PropertyGroup Label=\"Configuration\">", "    <A>1</A>", "    <B />", "  </PropertyGroup>");
		string[] texts =
		[
			$"<?xml version=\"1.0\" encoding=\"utf-8\"?><Project xmlns=\"{MSBuildFile.Namespace}\"><PropertyGroup Label=\"Configuration\"><A>1</A><B/></PropertyGroup></Project>",
			$"<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<Project xmlns=\"{MSBuildFile.Namespace}\">\n\t<PropertyGroup Label='Configuration'>\n\t\t<A>1</A>\n\t\t<B />\n\t</PropertyGroup>\n</Project>\n",
		];
		foreach (string text in texts)
		{
			Assert.AreEqual(expected, MSBuildFile.Save(MSBuildFile.Parse(text)), text);
		}
	}

	/// <summary>
	/// Checks that items are written in the order they are appended, with their metadata as elements
	/// </summary>
	[TestMethod]
	public void ItemsKeepAppendOrder()
	{
		ProjectRootElement root = MSBuildFile.Create();
		ProjectItemGroupElement group = MSBuildFile.AppendItemGroup(root);
		MSBuildFile.AppendItem(group, "ProjectReference", "B.csproj").AddMetadata("Private", "false");
		MSBuildFile.AppendItem(group, "ProjectReference", "A.csproj");
		Assert.AreEqual(GetProjectText(
			"  <ItemGroup>",
			"    <ProjectReference Include=\"B.csproj\">",
			"      <Private>false</Private>",
			"    </ProjectReference>",
			"    <ProjectReference Include=\"A.csproj\" />",
			"  </ItemGroup>"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Gets the text of an MSBuild file with the given lines inside its Project element
	/// </summary>
	/// <param name="lines">Lines inside the Project element</param>
	/// <returns>The text of the file</returns>
	internal static string GetProjectText(params string[] lines)
	{
		string[] allLines = ["<?xml version=\"1.0\" encoding=\"utf-8\"?>", $"<Project xmlns=\"{MSBuildFile.Namespace}\">", .. lines, "</Project>", ""];
		return String.Join(Environment.NewLine, allLines);
	}
}
