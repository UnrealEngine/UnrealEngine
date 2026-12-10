// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Security;
using System.Xml.Linq;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the MSBuild and XML escaping helpers
/// </summary>
[TestClass]
public class MSBuildEscapingTests
{
	/// <summary>
	/// Paths that contain MSBuild or XML syntax
	/// </summary>
	static readonly string[] s_specialPaths =
	[
		@"C:\R&D\Source\Main.cpp",
		@"C:\Work\<Branch>\Main.cpp",
		@"C:\Work\A;B\Main.cpp",
		@"C:\Work\100%\Main.cpp",
		@"C:\Work\$(Foo)\Main.cpp",
		@"C:\Work\It's\Main.cpp",
		@"C:\Work\%3B\@(Items)\*?.cpp",
	];

	/// <summary>
	/// Preprocessor definitions that contain MSBuild or XML syntax
	/// </summary>
	static readonly string[] s_specialDefines =
	[
		"PLAIN=1",
		"AMP=a&b",
		"LESS=(1<<2)",
		"LIST=\"a;b\"",
		"PERCENT=50%",
		"DOLLAR=$(Configuration)",
		"QUOTE='q'",
	];

	/// <summary>
	/// Checks that EscapeLiteral escapes MSBuild syntax and leaves XML markup alone
	/// </summary>
	[TestMethod]
	public void EscapeLiteralEscapesMSBuildSyntax()
	{
		Assert.AreEqual(@"C:\R&D\<x>%3B100%25\%24(Foo)\It%27s\%40(I)\%2A%3F.h", MSBuildEscaping.EscapeLiteral(@"C:\R&D\<x>;100%\$(Foo)\It's\@(I)\*?.h"));
	}

	/// <summary>
	/// Checks that EscapeLiteral escapes $ and @ only where they start a property or item reference
	/// </summary>
	[TestMethod]
	public void EscapeLiteralEscapesDollarAndAtOnlyBeforeParenthesis()
	{
		const string AssetPath = @"..\..\Resources\Mac\Assets.xcassets\AppIcon.appiconset\icon_128x128@2x.png";
		Assert.AreSame(AssetPath, MSBuildEscaping.EscapeLiteral(AssetPath));
		Assert.IsFalse(MSBuildEscaping.LiteralNeedsEscaping(AssetPath));
		Assert.AreEqual(@"C:\$Recycle.Bin\Cost$", MSBuildEscaping.EscapeLiteral(@"C:\$Recycle.Bin\Cost$"));
		Assert.AreEqual("$%24(A)@%40(B)", MSBuildEscaping.EscapeLiteral("$$(A)@@(B)"));
		Assert.IsTrue(MSBuildEscaping.LiteralNeedsEscaping("@(B)"));
	}

	/// <summary>
	/// Checks that EscapeLiteral returns text without MSBuild syntax unchanged
	/// </summary>
	[TestMethod]
	public void EscapeLiteralKeepsPlainText()
	{
		const string PlainPath = @"..\..\Engine\Source\Runtime\Core\Public\CoreMinimal.h";
		Assert.AreSame(PlainPath, MSBuildEscaping.EscapeLiteral(PlainPath));
		Assert.IsFalse(MSBuildEscaping.LiteralNeedsEscaping(PlainPath));
		Assert.AreEqual(@"C:\Program Files (x86)\Windows Kits\10\Include", MSBuildEscaping.EscapeLiteral(@"C:\Program Files (x86)\Windows Kits\10\Include"));
		Assert.AreEqual("WITH_EDITOR=1", MSBuildEscaping.EscapeLiteral("WITH_EDITOR=1"));
		Assert.AreEqual("UE_APP_NAME=\"Name\"", MSBuildEscaping.EscapeLiteral("UE_APP_NAME=\"Name\""));
	}

	/// <summary>
	/// Checks that UnescapeLiteral restores every value that EscapeLiteral escaped
	/// </summary>
	[TestMethod]
	public void UnescapeLiteralReversesEscapeLiteral()
	{
		foreach (string value in s_specialPaths.Concat(s_specialDefines))
		{
			Assert.AreEqual(value, MSBuildEscaping.UnescapeLiteral(MSBuildEscaping.EscapeLiteral(value)), value);
		}
	}

	/// <summary>
	/// Checks that UnescapeLiteral decodes %XX sequences as MSBuild does and keeps invalid ones
	/// </summary>
	[TestMethod]
	public void UnescapeLiteralDecodesLikeMSBuild()
	{
		Assert.AreEqual("a;b", MSBuildEscaping.UnescapeLiteral("a%3bb"));
		Assert.AreEqual("A", MSBuildEscaping.UnescapeLiteral("%41"));
		Assert.AreEqual("%G1%4%", MSBuildEscaping.UnescapeLiteral("%G1%4%"));
		Assert.AreEqual("$(SolutionDir)A'B", MSBuildEscaping.UnescapeLiteral("$(SolutionDir)A%27B"));
	}

	/// <summary>
	/// Checks that EscapeText escapes XML markup and leaves quotes and property references alone
	/// </summary>
	[TestMethod]
	public void EscapeTextEscapesOnlyMarkup()
	{
		Assert.AreEqual("$(AdditionalOptions) /Yu\"C:\\R&amp;D\\&lt;x&gt;.h\" 'q'", MSBuildEscaping.EscapeText("$(AdditionalOptions) /Yu\"C:\\R&D\\<x>.h\" 'q'"));
		const string CommandLine = "$(BuildBatchScript) -Target=\"Game Win64 Development -Project=\\\"$(SolutionDir)Game\\Game.uproject\\\"\" -WaitMutex";
		Assert.AreSame(CommandLine, MSBuildEscaping.EscapeText(CommandLine));
	}

	/// <summary>
	/// Checks that EscapeAttribute gives the same result as SecurityElement.Escape
	/// </summary>
	[TestMethod]
	public void EscapeAttributeMatchesSecurityElement()
	{
		foreach (string value in s_specialPaths.Concat(s_specialDefines).Append("\"quoted\""))
		{
			Assert.AreEqual(SecurityElement.Escape(value), MSBuildEscaping.EscapeAttribute(value), value);
		}
	}

	/// <summary>
	/// Checks that EscapeLiteralAttribute gives the same result as SecurityElement.Escape for paths without MSBuild syntax
	/// </summary>
	[TestMethod]
	public void EscapeLiteralAttributeMatchesSecurityElementForPathsWithoutMSBuildSyntax()
	{
		string[] paths =
		[
			@"..\..\Engine\Source\Runtime\Core\Private\Misc\Paths.cpp",
			@"..\..\..\MyGame\Plugins\Feature\Source\Feature.Build.cs",
			@"C:\Program Files (x86)\Windows Kits\10\Include\10.0.22621.0\ucrt",
			@"C:\R&D\Source\<Main>.cpp",
			@"Source\Runtime\Core",
			@"..\..\Resources\Mac\Assets.xcassets\AppIcon.appiconset\icon_16x16@2x.png",
		];
		foreach (string path in paths)
		{
			Assert.AreEqual(SecurityElement.Escape(path), MSBuildEscaping.EscapeLiteralAttribute(path), path);
		}
	}

	/// <summary>
	/// Checks that escaping each literal before joining keeps the separators and property references intact
	/// </summary>
	[TestMethod]
	public void LiteralSegmentsAreEscapedBeforeTheyAreCombined()
	{
		string defines = MSBuildEscaping.EscapeText(";" + String.Join(';', s_specialDefines.Select(MSBuildEscaping.EscapeLiteral)));
		Assert.AreEqual(";PLAIN=1;AMP=a&amp;b;LESS=(1&lt;&lt;2);LIST=\"a%3Bb\";PERCENT=50%25;DOLLAR=%24(Configuration);QUOTE=%27q%27", defines);

		string includePath = "$(IncludePath);" + String.Join(';', s_specialPaths.Select(MSBuildEscaping.EscapeLiteral)) + ";$(DefaultSystemIncludePaths);";
		string[] segments = includePath.Split(';');
		Assert.AreEqual(s_specialPaths.Length + 3, segments.Length);
		Assert.AreEqual("$(IncludePath)", segments[0]);
		Assert.AreEqual("$(DefaultSystemIncludePaths)", segments[^2]);
		Assert.IsTrue(segments.Skip(1).Take(s_specialPaths.Length).Select(MSBuildEscaping.UnescapeLiteral).SequenceEqual(s_specialPaths));
	}

	/// <summary>
	/// Checks that escaped paths read back unchanged through an XML parser and MSBuild unescaping
	/// </summary>
	[TestMethod]
	public void EscapedValuesSurviveXmlAndMSBuildReading()
	{
		foreach (string path in s_specialPaths)
		{
			string xml = $"<ClCompile Include=\"{MSBuildEscaping.EscapeLiteralAttribute(path)}\"><ForcedIncludeFiles>$(SolutionDir){MSBuildEscaping.EscapeLiteralText(path)}</ForcedIncludeFiles></ClCompile>";
			XElement element = XElement.Parse(xml);
			string include = (string?)element.Attribute("Include") ?? "";
			string forcedIncludes = (string?)element.Element("ForcedIncludeFiles") ?? "";
			Assert.AreEqual(path, MSBuildEscaping.UnescapeLiteral(include), xml);
			Assert.AreEqual("$(SolutionDir)" + path, MSBuildEscaping.UnescapeLiteral(forcedIncludes), xml);
			Assert.IsFalse(include.Contains('$', StringComparison.Ordinal), xml);
			Assert.AreEqual(1, forcedIncludes.Split('$').Length - 1, xml);
		}
	}
}
