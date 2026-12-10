// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the JSON style options of Visual Studio workspace generation
/// </summary>
[TestClass]
public class VSWorkspaceProjectFileGeneratorTests
{
	/// <summary>
	/// Checks that the JSON style is compact without a style argument
	/// </summary>
	[TestMethod]
	public void JsonStyleIsCompactWithoutAStyleArgument()
	{
		Assert.AreEqual(JsonWriterStyle.Compact, CreateGenerator([]).JsonStyle);
	}

	/// <summary>
	/// Checks that the JSON style is compact with -Minimize
	/// </summary>
	[TestMethod]
	public void JsonStyleIsCompactWithMinusMinimize()
	{
		Assert.AreEqual(JsonWriterStyle.Compact, CreateGenerator(["-Minimize"]).JsonStyle);
	}

	/// <summary>
	/// Checks that the JSON style is readable with -Indented
	/// </summary>
	[TestMethod]
	public void JsonStyleIsReadableWithMinusIndented()
	{
		Assert.AreEqual(JsonWriterStyle.Readable, CreateGenerator(["-Indented"]).JsonStyle);
	}

	/// <summary>
	/// Creates a workspace generator without a game project
	/// </summary>
	/// <param name="arguments">The command-line arguments of the generator</param>
	/// <returns>The generator</returns>
	private static VSWorkspaceProjectFileGenerator CreateGenerator(string[] arguments)
	{
		return new(null, new CSharpProjectCache(NullLogger.Instance), new CommandLineArguments(arguments));
	}
}
