// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace AutomationTool.Tests.AutomationUtils;

[TestClass]
public class DotNetCommandTests
{
	private DirectoryReference _directory = null!;
	private FileReference _dotNetFile = null!;

	[TestInitialize]
	public void Initialize()
	{
		_directory = new DirectoryReference(Directory.CreateTempSubdirectory("DotNetCommandTests ").FullName);
		_dotNetFile = FileReference.Combine(_directory, "dotnet.exe");
	}

	[TestCleanup]
	public void Cleanup() => Directory.Delete(_directory.FullName, recursive: true);

	[TestMethod]
	public void MissingExecutableFailsBeforeStartingAProcess()
	{
		AutomationException exception = Assert.ThrowsExactly<AutomationException>(() => DotNetCommand.Run(dotNetPath: _dotNetFile));
		StringAssert.Contains(exception.Message, _dotNetFile.FullName);
	}

	[TestMethod]
	public void EnvironmentPinsInstallationAndPreservesCallerAndParentState()
	{
		Dictionary<string, string> supplied = new()
		{
			["CUSTOM"] = "value",
			["EMPTY"] = String.Empty,
			["PATH"] = "caller-path",
			["DOTNET_ROOT"] = "caller-root",
			["DOTNET_ROLL_FORWARD"] = "Disable",
			["MSBuildEnableWorkloadResolver"] = "true",
		};
		Dictionary<string, string> original = new(supplied);
		string? parentPath = Environment.GetEnvironmentVariable("PATH");
		string? parentRoot = Environment.GetEnvironmentVariable("DOTNET_ROOT");
		string currentDirectory = Environment.CurrentDirectory;
		string currentPath = String.Join(Path.PathSeparator, "tools", "other/DotNet", "compiler", "another/dotnet/sdk");

		Dictionary<string, string> actual = DotNetCommand.CreateEnvironment(_dotNetFile, supplied, currentPath);

		CollectionAssert.AreEquivalent(original.ToArray(), supplied.ToArray());
		Assert.AreEqual(parentPath, Environment.GetEnvironmentVariable("PATH"));
		Assert.AreEqual(parentRoot, Environment.GetEnvironmentVariable("DOTNET_ROOT"));
		Assert.AreEqual(currentDirectory, Environment.CurrentDirectory);
		Assert.AreEqual(String.Join(Path.PathSeparator, _directory.FullName, "tools", "compiler"), actual["PATH"]);
		Assert.AreEqual("value", actual["CUSTOM"]);
		Assert.AreEqual(String.Empty, actual["EMPTY"]);
		Assert.AreEqual(_directory.FullName, actual["DOTNET_ROOT"]);
		Assert.AreEqual(_dotNetFile.FullName, actual["DOTNET_HOST_PATH"]);
		Assert.AreEqual(_directory.FullName, actual["DOTNET_MSBUILD_SDK_RESOLVER_CLI_DIR"]);
		Assert.AreEqual("0", actual["DOTNET_MULTILEVEL_LOOKUP"]);
		Assert.AreEqual("Major", actual["DOTNET_ROLL_FORWARD"]);
		Assert.AreEqual("false", actual["MSBuildEnableWorkloadResolver"]);
	}

	[TestMethod]
	public void MissingSdkAndParentPathAreSupported()
	{
		Dictionary<string, string> actual = DotNetCommand.CreateEnvironment(_dotNetFile, null, null);
		Assert.AreEqual($"{_directory.FullName}{Path.PathSeparator}", actual["PATH"]);
		Assert.IsFalse(actual.ContainsKey("MSBuildSDKsPath"));
		Assert.IsFalse(actual.ContainsKey("DOTNET_MSBUILD_SDK_RESOLVER_SDKS_DIR"));
	}

	[TestMethod]
	public void SdkDirectoryWithoutSdksDoesNotSetSdkOverrides()
	{
		DirectoryReference.CreateDirectory(DirectoryReference.Combine(_directory, "sdk", "incomplete"));
		Dictionary<string, string> actual = DotNetCommand.CreateEnvironment(_dotNetFile, null, String.Empty);
		Assert.IsFalse(actual.ContainsKey("MSBuildSDKsPath"));
		Assert.IsFalse(actual.ContainsKey("DOTNET_MSBUILD_SDK_RESOLVER_SDKS_VER"));
	}

	[TestMethod]
	public void SdkDiscoveryOverridesCallerSettingsWithSelectedSdk()
	{
		DirectoryReference versionDirectory = DirectoryReference.Combine(_directory, "sdk", "10.0.203");
		DirectoryReference sdksDirectory = DirectoryReference.Combine(versionDirectory, "Sdks");
		DirectoryReference.CreateDirectory(sdksDirectory);
		Dictionary<string, string> supplied = new() { ["MSBuildSDKsPath"] = "caller-sdk" };

		Dictionary<string, string> actual = DotNetCommand.CreateEnvironment(_dotNetFile, supplied, String.Empty);

		Assert.AreEqual(sdksDirectory.FullName, actual["DOTNET_MSBUILD_SDK_RESOLVER_SDKS_DIR"]);
		Assert.AreEqual(sdksDirectory.FullName, actual["MSBuildSDKsPath"]);
		Assert.AreEqual(versionDirectory.FullName, actual["MSBuildExtensionsPath"]);
		Assert.AreEqual(FileReference.Combine(versionDirectory, "MSBuild.dll").FullName, actual["MSBUILD_EXE_PATH"]);
		Assert.AreEqual("10.0.203", actual["DOTNET_MSBUILD_SDK_RESOLVER_SDKS_VER"]);
		Assert.AreEqual("caller-sdk", supplied["MSBuildSDKsPath"]);
	}

	[TestMethod]
	[DataRow(0, 1)]
	[DataRow(1, 2)] // Regression: SpawnTaskBase previously rejected this before DotNetTask checked ErrorLevel.
	[DataRow(2, 3)]
	public void ExitCodesBelowThresholdSucceed(int exitCode, int errorLevel)
	{
		DotNetCommand.CheckExitCode(exitCode, errorLevel);
	}

	[TestMethod]
	[DataRow(-1, 1)]
	[DataRow(-1, Int32.MaxValue)]
	[DataRow(0, 0)]
	[DataRow(1, 1)]
	[DataRow(2, 2)]
	[DataRow(3, 2)]
	public void NegativeExitCodesAndCodesAtOrAboveThresholdFail(int exitCode, int errorLevel)
	{
		AutomationException exception = Assert.ThrowsExactly<AutomationException>(() => DotNetCommand.CheckExitCode(exitCode, errorLevel));
		Assert.AreEqual(AutomationExceptionOutputFormat.Silent, exception.OutputFormat);
		StringAssert.Contains(exception.Message, $"({exitCode})");
	}
}
