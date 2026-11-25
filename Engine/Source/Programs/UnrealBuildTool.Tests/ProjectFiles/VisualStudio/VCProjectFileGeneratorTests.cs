// Copyright Epic Games, Inc. All Rights Reserved.

using System.Linq;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for the solution formats that the Visual Studio generator writes
/// </summary>
[TestClass]
public class VCProjectFileGeneratorTests
{
	/// <summary>
	/// Checks that a .sln is always written for Visual Studio 2022
	/// </summary>
	[TestMethod]
	public void TestShouldWriteSlnForVisualStudio2022()
	{
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.VisualStudio2022, writeOnlySlnxForVisualStudio2026: false));
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.VisualStudio2022, writeOnlySlnxForVisualStudio2026: true));
	}

	/// <summary>
	/// Checks that -SlnxOnly stops the .sln for Visual Studio 2026
	/// </summary>
	[TestMethod]
	public void TestShouldWriteSlnForVisualStudio2026()
	{
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.VisualStudio2026, writeOnlySlnxForVisualStudio2026: false));
		Assert.IsFalse(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.VisualStudio2026, writeOnlySlnxForVisualStudio2026: true));
	}

	/// <summary>
	/// Checks that a .sln is always written for an unresolved format
	/// </summary>
	[TestMethod]
	public void TestShouldWriteSlnForUnresolvedFormat()
	{
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.Default, writeOnlySlnxForVisualStudio2026: false));
		Assert.IsTrue(VCProjectFileGenerator.ShouldWriteSln(VCProjectFileFormat.Default, writeOnlySlnxForVisualStudio2026: true));
	}

	/// <summary>
	/// Checks that -SlnxOnly sets WriteOnlySlnxForVisualStudio2026
	/// </summary>
	[TestMethod]
	public void TestSlnxOnlyCommandLineOption()
	{
		VCProjectFileSettings settings = new();
		new CommandLineArguments([]).ApplyTo(settings);
		Assert.IsFalse(settings.WriteOnlySlnxForVisualStudio2026);

		CommandLineArguments arguments = new(["-SlnxOnly"]);
		arguments.ApplyTo(settings);
		Assert.IsTrue(settings.WriteOnlySlnxForVisualStudio2026);
		Assert.IsFalse(arguments.GetUnusedArguments().Any());
	}
}
