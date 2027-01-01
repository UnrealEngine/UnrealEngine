// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool;

namespace Gauntlet.Tests.Platform.Windows;

/// <summary>
/// Reading the compiler that an instrumented build recorded for its PGO profile
/// </summary>
[TestClass]
public sealed class WindowsPGOProfileCompilerTests
{
	private string _profileDirectory = String.Empty;
	private string _profile = String.Empty;

	/// <summary>
	/// Creates an empty profile directory
	/// </summary>
	[TestInitialize]
	public void CreateProfileDirectory()
	{
		_profileDirectory = Directory.CreateTempSubdirectory(nameof(WindowsPGOProfileCompilerTests)).FullName;
		_profile = Path.Join(_profileDirectory, "Game-Win64-Shipping.profdata");
	}

	/// <summary>
	/// Deletes the profile directory
	/// </summary>
	[TestCleanup]
	public void DeleteProfileDirectory() => Directory.Delete(_profileDirectory, true);

	/// <summary>
	/// The record beside the profile wins over the record of the directory
	/// </summary>
	[TestMethod]
	public void Read_ProfileRecord_IsPreferred()
	{
		File.WriteAllLines($"{_profile}.compiler-info.txt", [nameof(WindowsCompiler.EpicClang), "23.1.8"]);
		File.WriteAllLines(Path.Join(_profileDirectory, "PGOProfileCompilerInfo.txt"), [nameof(WindowsCompiler.Clang), "20.1.8"]);

		WindowsPGOProfileCompiler profileCompiler = WindowsPGOProfileCompiler.Read(_profile);

		Assert.AreEqual(WindowsCompiler.EpicClang, profileCompiler.Compiler);
		Assert.AreEqual("23.1.8", profileCompiler.Version);
	}

	/// <summary>
	/// The record of the directory is used when the profile has none
	/// </summary>
	[TestMethod]
	public void Read_DirectoryRecord_IsUsed()
	{
		File.WriteAllLines(Path.Join(_profileDirectory, "PGOProfileCompilerInfo.txt"), [nameof(WindowsCompiler.Clang), "20.1.8"]);

		WindowsPGOProfileCompiler profileCompiler = WindowsPGOProfileCompiler.Read(_profile);

		Assert.AreEqual(WindowsCompiler.Clang, profileCompiler.Compiler);
		Assert.AreEqual("20.1.8", profileCompiler.Version);
	}

	/// <summary>
	/// A missing record gives no compiler
	/// </summary>
	[TestMethod]
	public void Read_NoRecord_HasNoCompiler()
	{
		WindowsPGOProfileCompiler profileCompiler = WindowsPGOProfileCompiler.Read(_profile);

		Assert.IsNull(profileCompiler.Compiler);
		Assert.IsNull(profileCompiler.Version);
	}

	/// <summary>
	/// An MSVC profile cannot be merged with llvm-profdata
	/// </summary>
	[TestMethod]
	public void GetMergeToolPath_MsvcRecord_Throws()
	{
		File.WriteAllLines($"{_profile}.compiler-info.txt", [nameof(WindowsCompiler.VisualStudio2022), "14.44.35207"]);

		AutomationException exception = Assert.ThrowsExactly<AutomationException>(() => WindowsPGOProfileCompiler.GetMergeToolPath(_profile));

		StringAssert.Contains(exception.Message, nameof(WindowsCompiler.VisualStudio2022), StringComparison.Ordinal);
	}
}
