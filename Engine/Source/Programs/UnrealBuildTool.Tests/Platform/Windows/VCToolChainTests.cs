// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests the compile pdb check and the debug info argument of VCToolChain
/// </summary>
[TestClass]
public class VCToolChainTests
{
	/// <summary>
	/// Checks that a Clang, EpicClang, ClangCustom or Intel compile writes no compile pdb with UsePDBFiles and with SupportEditAndContinue
	/// </summary>
	/// <param name="compiler">Compiler of the target</param>
	/// <param name="usePdbFiles">Value of UsePDBFiles</param>
	/// <param name="supportEditAndContinue">Value of SupportEditAndContinue</param>
	[TestMethod]
	[DataRow(WindowsCompiler.Clang, true, false)]
	[DataRow(WindowsCompiler.Clang, false, true)]
	[DataRow(WindowsCompiler.EpicClang, true, false)]
	[DataRow(WindowsCompiler.EpicClang, false, true)]
	[DataRow(WindowsCompiler.ClangCustom, true, false)]
	[DataRow(WindowsCompiler.ClangCustom, false, true)]
	[DataRow(WindowsCompiler.Intel, true, false)]
	[DataRow(WindowsCompiler.Intel, false, true)]
	public void ClangCompileWithPdbSettingWritesNoCompilePdb(WindowsCompiler compiler, bool usePdbFiles, bool supportEditAndContinue)
	{
		Assert.IsFalse(VCToolChain.UsesCompilePdb(compiler, CreateCompileEnvironment(usePdbFiles, supportEditAndContinue)));
	}

	/// <summary>
	/// Regression guard: checks that a VisualStudio2022 or VisualStudio2026 compile writes a compile pdb with UsePDBFiles and with SupportEditAndContinue
	/// </summary>
	/// <param name="compiler">Compiler of the target</param>
	/// <param name="usePdbFiles">Value of UsePDBFiles</param>
	/// <param name="supportEditAndContinue">Value of SupportEditAndContinue</param>
	[TestMethod]
	[DataRow(WindowsCompiler.VisualStudio2022, true, false)]
	[DataRow(WindowsCompiler.VisualStudio2022, false, true)]
	[DataRow(WindowsCompiler.VisualStudio2026, true, false)]
	[DataRow(WindowsCompiler.VisualStudio2026, false, true)]
	public void MsvcCompileWithPdbSettingWritesCompilePdb(WindowsCompiler compiler, bool usePdbFiles, bool supportEditAndContinue)
	{
		Assert.IsTrue(VCToolChain.UsesCompilePdb(compiler, CreateCompileEnvironment(usePdbFiles, supportEditAndContinue)));
	}

	/// <summary>
	/// Regression guard: checks that a compile writes no compile pdb for each compiler other than the obsolete VisualStudioUnsupported without UsePDBFiles and SupportEditAndContinue
	/// </summary>
	/// <param name="compiler">Compiler of the target</param>
	[TestMethod]
	[DataRow(WindowsCompiler.Default)]
	[DataRow(WindowsCompiler.Clang)]
	[DataRow(WindowsCompiler.EpicClang)]
	[DataRow(WindowsCompiler.ClangCustom)]
	[DataRow(WindowsCompiler.Intel)]
	[DataRow(WindowsCompiler.VisualStudio2022)]
	[DataRow(WindowsCompiler.VisualStudio2026)]
	public void NoCompilePdbWithoutPdbSettings(WindowsCompiler compiler)
	{
		Assert.IsFalse(VCToolChain.UsesCompilePdb(compiler, CreateCompileEnvironment(false, false)));
	}

	/// <summary>
	/// Checks that the debug info argument of a Clang, EpicClang, ClangCustom or Intel compile is /Z7 with UsePDBFiles and with SupportEditAndContinue
	/// </summary>
	/// <param name="compiler">Compiler of the target</param>
	/// <param name="usePdbFiles">Value of UsePDBFiles</param>
	/// <param name="supportEditAndContinue">Value of SupportEditAndContinue</param>
	[TestMethod]
	[DataRow(WindowsCompiler.Clang, true, false)]
	[DataRow(WindowsCompiler.Clang, false, true)]
	[DataRow(WindowsCompiler.EpicClang, true, false)]
	[DataRow(WindowsCompiler.EpicClang, false, true)]
	[DataRow(WindowsCompiler.ClangCustom, true, false)]
	[DataRow(WindowsCompiler.ClangCustom, false, true)]
	[DataRow(WindowsCompiler.Intel, true, false)]
	[DataRow(WindowsCompiler.Intel, false, true)]
	public void ClangDebugInfoIsZ7WithPdbSettings(WindowsCompiler compiler, bool usePdbFiles, bool supportEditAndContinue)
	{
		Assert.AreEqual("/Z7", VCToolChain.GetDebugInfoArgument(compiler, CreateCompileEnvironment(usePdbFiles, supportEditAndContinue)));
	}

	/// <summary>
	/// Regression guard: checks that the debug info argument of a Default, VisualStudio2022 or VisualStudio2026 compile is /Zi with UsePDBFiles and /ZI with SupportEditAndContinue
	/// </summary>
	/// <param name="compiler">Compiler of the target</param>
	/// <param name="usePdbFiles">Value of UsePDBFiles</param>
	/// <param name="supportEditAndContinue">Value of SupportEditAndContinue</param>
	/// <param name="expected">Expected argument</param>
	[TestMethod]
	[DataRow(WindowsCompiler.Default, true, false, "/Zi")]
	[DataRow(WindowsCompiler.Default, false, true, "/ZI")]
	[DataRow(WindowsCompiler.VisualStudio2022, true, false, "/Zi")]
	[DataRow(WindowsCompiler.VisualStudio2022, false, true, "/ZI")]
	[DataRow(WindowsCompiler.VisualStudio2026, true, false, "/Zi")]
	[DataRow(WindowsCompiler.VisualStudio2026, false, true, "/ZI")]
	public void MsvcDebugInfoIsZiOrZIWithPdbSettings(WindowsCompiler compiler, bool usePdbFiles, bool supportEditAndContinue, string expected)
	{
		Assert.AreEqual(expected, VCToolChain.GetDebugInfoArgument(compiler, CreateCompileEnvironment(usePdbFiles, supportEditAndContinue)));
	}

	/// <summary>
	/// Creates a Win64 x64 Development compile environment with the pdb settings that UEBuildTarget copies from the rules of a target
	/// </summary>
	/// <param name="usePdbFiles">Value of UsePDBFiles</param>
	/// <param name="supportEditAndContinue">Value of SupportEditAndContinue</param>
	/// <returns>The compile environment</returns>
	private static CppCompileEnvironment CreateCompileEnvironment(bool usePdbFiles, bool supportEditAndContinue)
	{
		return new CppCompileEnvironment(UnrealTargetPlatform.Win64, CppConfiguration.Development, new UnrealArchitectures(UnrealArch.X64), SourceFileMetadataCache.CreateHierarchy(null, new TestLogger())) { UsePDBFiles = usePdbFiles, SupportEditAndContinue = supportEditAndContinue };
	}
}
