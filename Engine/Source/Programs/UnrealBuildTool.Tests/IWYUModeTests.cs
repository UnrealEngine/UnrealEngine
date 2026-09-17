// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

[TestClass]
public class IWYUModeTests
{
	// Every spelling below is taken from a real include in Engine/Source.
	private static void AssertCandidates(string includeText, params string[] expected)
	{
		CollectionAssert.AreEqual(expected, IWYUMode.GetCompiledPlatformHeaderCandidates(includeText, "Windows"));
	}

	[TestMethod]
	public void TestPlainFormExpandsToDirectoryAndExtensionForms()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER(PlatformString.h)",
			"Windows/WindowsPlatformString.h", "WindowsPlatformString.h");
	}

	[TestMethod]
	public void TestPlainFormIgnoresTrailingPragmaComment()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER(PlatformFile.h) // IWYU pragma: export",
			"Windows/WindowsPlatformFile.h", "WindowsPlatformFile.h");
	}

	[TestMethod]
	public void TestPlainFormKeepsSuffixExtension()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER(StaticShaderPlatform.inl)",
			"Windows/WindowsStaticShaderPlatform.inl", "WindowsStaticShaderPlatform.inl");
	}

	[TestMethod]
	public void TestGeneratedFormIsNeverInADirectory()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_GENERATED(RHIShaderPlatform.h)",
			"WindowsRHIShaderPlatform.h");
	}

	[TestMethod]
	public void TestPrefixedFormWithSpaceAfterComma()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(Framework/Text, PlatformTextField.h)",
			"Framework/Text/Windows/WindowsPlatformTextField.h", "Framework/Text/WindowsPlatformTextField.h");
	}

	[TestMethod]
	public void TestPrefixedFormWithoutSpaceAfterComma()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(Platform,TestRunner.h)",
			"Platform/Windows/WindowsTestRunner.h", "Platform/WindowsTestRunner.h");
	}

	[TestMethod]
	public void TestPrefixedFormWithNestedPrefix()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(Apple/Platform, PlatformDynamicRHI.h)",
			"Apple/Platform/Windows/WindowsPlatformDynamicRHI.h", "Apple/Platform/WindowsPlatformDynamicRHI.h");
	}

	[TestMethod]
	public void TestUnrelatedMacroExpandsToNothing()
	{
		AssertCandidates("UE_INLINE_GENERATED_CPP_BY_NAME(JsonObject)");
		AssertCandidates("MY_SPECIAL_INCLUDE");
		AssertCandidates("\"HAL/PlatformString.h\"");
		AssertCandidates("<string.h>");
	}

	[TestMethod]
	public void TestMalformedMacroExpandsToNothing()
	{
		AssertCandidates("COMPILED_PLATFORM_HEADER");
		AssertCandidates("COMPILED_PLATFORM_HEADER(PlatformString.h");
		AssertCandidates("COMPILED_PLATFORM_HEADER_WITH_PREFIX(PlatformTextField.h)");
	}
}
