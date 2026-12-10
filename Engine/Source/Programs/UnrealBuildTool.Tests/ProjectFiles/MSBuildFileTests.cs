// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	/// Checks that a parsed file whose empty property A has a close tag keeps the close tag, and gets a second final line break, when its whitespace is kept
	/// </summary>
	[TestMethod]
	public void ParsedEmptyPropertyAWithCloseTagKeepsCloseTagWithPreserveFormatting()
	{
		string text = GetProjectText("  <PropertyGroup Label=\"Configuration\">", "    <A></A>", "    <B>1</B>", "  </PropertyGroup>");
		Assert.AreEqual(text + Environment.NewLine, MSBuildFile.Save(MSBuildFile.Parse(text, preserveFormatting: true)));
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
	/// Checks that an item group with the label ProjectConfigurations is written with that label
	/// </summary>
	[TestMethod]
	public void ItemGroupWithLabelProjectConfigurationsIsWrittenWithThatLabel()
	{
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendItemGroup(root, "ProjectConfigurations");
		Assert.AreEqual(GetProjectText("  <ItemGroup Label=\"ProjectConfigurations\" />"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that an import group with a condition and the label PropertySheets is written with the condition before the label
	/// </summary>
	[TestMethod]
	public void ImportGroupWithConditionAndLabelPropertySheetsWritesConditionBeforeLabel()
	{
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendImportGroup(root, "PropertySheets", "'$(Configuration)|$(Platform)'=='Debug|x64'");
		Assert.AreEqual(GetProjectText("  <ImportGroup Condition=\"'$(Configuration)|$(Platform)'=='Debug|x64'\" Label=\"PropertySheets\" />"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that an item definition group with the condition '$(Configuration)|$(Platform)'=='Debug|x64' is written with that condition
	/// </summary>
	[TestMethod]
	public void ItemDefinitionGroupWithConditionDebugX64IsWrittenWithThatCondition()
	{
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendItemDefinitionGroup(root, "'$(Configuration)|$(Platform)'=='Debug|x64'");
		Assert.AreEqual(GetProjectText("  <ItemDefinitionGroup Condition=\"'$(Configuration)|$(Platform)'=='Debug|x64'\" />"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that copies of a property group conditioned on '$(A)'=='B' and of an item definition group are appended in that order after an import already in the file
	/// </summary>
	[TestMethod]
	public void CopiesOfPropertyGroupWithConditionAEqualsBAndItemDefinitionGroupAreAppendedAfterImport()
	{
		ProjectRootElement source = MSBuildFile.Create();
		MSBuildFile.AppendPropertyGroup(source, "'$(A)'=='B'").AddProperty("C", "1");
		MSBuildFile.AppendItemDefinitionGroup(source).AddItemDefinition("NMakeCompile").AddMetadata("D", "2");
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendImport(root, "A.props");
		MSBuildFile.AppendCopies(root, source);
		Assert.AreEqual(GetProjectText(
			"  <Import Project=\"A.props\" />",
			"  <PropertyGroup Condition=\"'$(A)'=='B'\">",
			"    <C>1</C>",
			"  </PropertyGroup>",
			"  <ItemDefinitionGroup>",
			"    <NMakeCompile>",
			"      <D>2</D>",
			"    </NMakeCompile>",
			"  </ItemDefinitionGroup>"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that a fragment with the target A, which holds a property group conditioned on Debug and an Exec task, is saved unchanged
	/// </summary>
	[TestMethod]
	public void FragmentTargetAWithDebugPropertyGroupAndExecIsSavedUnchanged()
	{
		string[] lines =
		[
			"  <Target Name=\"A\" Condition=\"'$(Platform)' == 'P'\" BeforeTargets=\"B\">",
			"    <PropertyGroup Condition=\"'$(Configuration)' == 'Debug'\">",
			"      <Script>x &amp; y</Script>",
			"    </PropertyGroup>",
			"    <Exec Command=\"$(Script)\" />",
			"  </Target>",
		];
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendFragment(root, String.Join(Environment.NewLine, lines), "Test");
		Assert.AreEqual(GetProjectText(lines), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that an import fragment with the Condition attribute before the Project attribute keeps that order
	/// </summary>
	[TestMethod]
	public void FragmentImportWithConditionBeforeProjectKeepsThatOrder()
	{
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendFragment(root, "  <Import Condition=\"Exists('A.props')\" Project=\"A.props\" />" + Environment.NewLine, "Test");
		Assert.AreEqual(GetProjectText("  <Import Condition=\"Exists('A.props')\" Project=\"A.props\" />"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that the property fragments A and B are appended to a property group in that order, after the property Z already in it
	/// </summary>
	[TestMethod]
	public void FragmentPropertiesAAndBAreAppendedInThatOrderAfterPropertyZ()
	{
		ProjectRootElement root = MSBuildFile.Create();
		ProjectPropertyGroupElement group = MSBuildFile.AppendPropertyGroup(root);
		group.AddProperty("Z", "0");
		MSBuildFile.AppendFragment(group, "    <A>1</A>" + Environment.NewLine, "Test");
		MSBuildFile.AppendFragment(group, "    <B>$(C)</B>" + Environment.NewLine, "Test");
		Assert.AreEqual(GetProjectText("  <PropertyGroup>", "    <Z>0</Z>", "    <A>1</A>", "    <B>$(C)</B>", "  </PropertyGroup>"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that the empty property B of a fragment is written as a self-closing element
	/// </summary>
	[TestMethod]
	public void FragmentEmptyPropertyBIsWrittenSelfClosing()
	{
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendFragment(MSBuildFile.AppendPropertyGroup(root), "<A>1</A><B></B>", "Test");
		Assert.AreEqual(GetProjectText("  <PropertyGroup>", "    <A>1</A>", "    <B />", "  </PropertyGroup>"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that a fragment of only spaces and line breaks appends nothing to a file
	/// </summary>
	[TestMethod]
	public void FragmentOfSpacesAndLineBreaksAppendsNothingToFile()
	{
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendPropertyGroup(root);
		MSBuildFile.AppendFragment(root, "  \r\n  \n", "Test");
		Assert.AreEqual(GetProjectText("  <PropertyGroup />"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that a fragment of only spaces and a line break appends nothing to a property group
	/// </summary>
	[TestMethod]
	public void FragmentOfSpacesAndLineBreakAppendsNothingToPropertyGroup()
	{
		ProjectRootElement root = MSBuildFile.Create();
		ProjectPropertyGroupElement group = MSBuildFile.AppendPropertyGroup(root);
		MSBuildFile.AppendFragment(group, "    " + Environment.NewLine, "Test");
		Assert.AreEqual(GetProjectText("  <PropertyGroup />"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that fragments with a Choose, a UsingTask T, a ProjectExtensions and an Sdk S element give the text of a parsed file that holds those elements
	/// </summary>
	[TestMethod]
	public void FragmentsChooseUsingTaskTProjectExtensionsAndSdkSMatchParsedFile()
	{
		string[] fragments =
		[
			"<Choose><When Condition=\"'$(A)' == 'B'\"><PropertyGroup><C>1</C></PropertyGroup></When></Choose>",
			"<UsingTask TaskName=\"T\" AssemblyFile=\"T.dll\" />",
			"<ProjectExtensions><A>1</A></ProjectExtensions>",
			"<Sdk Name=\"S\" Version=\"1.0\" />",
		];
		ProjectRootElement root = MSBuildFile.Create();
		foreach (string fragment in fragments)
		{
			MSBuildFile.AppendFragment(root, fragment, "Test");
		}
		string expected = MSBuildFile.Save(MSBuildFile.Parse($"<?xml version=\"1.0\" encoding=\"utf-8\"?><Project xmlns=\"{MSBuildFile.Namespace}\">{String.Concat(fragments)}</Project>"));
		Assert.AreEqual(expected, MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that a fragment with a comment before a property group and a comment inside it is written as the property group without either comment
	/// </summary>
	[TestMethod]
	public void FragmentCommentsBeforeAndInsidePropertyGroupAreNotWritten()
	{
		ProjectRootElement root = MSBuildFile.Create();
		MSBuildFile.AppendFragment(root, "<!-- X --><PropertyGroup><!-- Y --><A>1</A></PropertyGroup>", "Test");
		Assert.AreEqual(GetProjectText("  <PropertyGroup>", "    <A>1</A>", "  </PropertyGroup>"), MSBuildFile.Save(root));
	}

	/// <summary>
	/// Checks that an unclosed property group throws a build exception that names the origin
	/// </summary>
	[TestMethod]
	public void FragmentUnclosedPropertyGroupThrowsWithOrigin()
	{
		BuildException exception = Assert.ThrowsExactly<BuildException>(() => MSBuildFile.AppendFragment(MSBuildFile.Create(), "<PropertyGroup><A>1</A>", "GetVisualStudioTargetsString of P"));
		StringAssert.Contains(exception.Message, "GetVisualStudioTargetsString of P", StringComparison.Ordinal);
	}

	/// <summary>
	/// Checks that an Exec element directly under the file throws a build exception that names the origin
	/// </summary>
	[TestMethod]
	public void FragmentExecUnderProjectThrowsWithOrigin()
	{
		BuildException exception = Assert.ThrowsExactly<BuildException>(() => MSBuildFile.AppendFragment(MSBuildFile.Create(), "<Exec Command=\"x\" />", "GetVisualStudioTargetsString of P"));
		StringAssert.Contains(exception.Message, "GetVisualStudioTargetsString of P", StringComparison.Ordinal);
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
