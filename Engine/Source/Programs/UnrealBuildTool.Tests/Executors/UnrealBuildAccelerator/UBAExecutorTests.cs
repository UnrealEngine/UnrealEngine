// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for how <see cref="UBAExecutor"/> finds the compile actions of a build, for the VsSdk metadata that it writes from the Win64 ones, for the compilers that it reports in telemetry, and for the actions it counts as cache checks
/// </summary>
[TestClass]
public sealed class UBAExecutorTests
{
	/// <summary>
	/// Checks that the toolchain version 14.44.35207 gives 14.44.35207
	/// </summary>
	[TestMethod]
	public void VsSdkOfOneToolChainVersionIsThatVersion()
	{
		string? version = UBAExecutor.GetVsSdkVersion(["14.44.35207"]);

		Assert.AreEqual("14.44.35207", version);
	}

	/// <summary>
	/// Checks that the toolchain versions 14.38.33130, 14.44.35207 and 14.38.33130, in that order, give 14.44.35207
	/// </summary>
	[TestMethod]
	public void VsSdkOfTwoToolChainVersionsIsTheHigherOne()
	{
		string? version = UBAExecutor.GetVsSdkVersion(["14.38.33130", "14.44.35207", "14.38.33130"]);

		Assert.AreEqual("14.44.35207", version);
	}

	/// <summary>
	/// Checks that an empty toolchain version, the toolchain version 14.44.35207 and the unparsable toolchain version unknown, in that order, give 14.44.35207
	/// </summary>
	[TestMethod]
	public void VsSdkSkipsEmptyAndUnparsableToolChainVersions()
	{
		string? version = UBAExecutor.GetVsSdkVersion(["", "14.44.35207", "unknown"]);

		Assert.AreEqual("14.44.35207", version);
	}

	/// <summary>
	/// Checks that no compile action gives no version
	/// </summary>
	[TestMethod]
	public void VsSdkIsNullWithoutCompileActions()
	{
		string? version = UBAExecutor.GetVsSdkVersion([]);

		Assert.IsNull(version);
	}

	/// <summary>
	/// Checks that the compiler EpicClang gives EpicClang
	/// </summary>
	[TestMethod]
	public void CompilersOfOneCompilerIsThatCompiler()
	{
		string compilers = UBAExecutor.GetCompilers([WindowsCompiler.EpicClang]);

		Assert.AreEqual(WindowsCompiler.EpicClang.ToString(), compilers);
	}

	/// <summary>
	/// Checks that the compilers VisualStudio2022, EpicClang and VisualStudio2022, in that order, give EpicClang and VisualStudio2022 in ordinal order, separated by a comma
	/// </summary>
	[TestMethod]
	public void CompilersOfTwoCompilersAreDistinctAndSorted()
	{
		string compilers = UBAExecutor.GetCompilers([WindowsCompiler.VisualStudio2022, WindowsCompiler.EpicClang, WindowsCompiler.VisualStudio2022]);

		Assert.AreEqual($"{WindowsCompiler.EpicClang},{WindowsCompiler.VisualStudio2022}", compilers);
	}

	/// <summary>
	/// Checks that no compile action gives an empty string
	/// </summary>
	[TestMethod]
	public void CompilersAreEmptyWithoutCompileActions()
	{
		string compilers = UBAExecutor.GetCompilers([]);

		Assert.AreEqual(String.Empty, compilers);
	}

	/// <summary>
	/// Checks that a compile action wrapped in two linked actions, as a build of more than one target wraps it, gives back that compile action
	/// </summary>
	[TestMethod]
	public void InnermostActionUnwrapsNestedLinkedActions()
	{
		Action compileAction = new(ActionType.Compile);
		LinkedAction mergedAction = new(new LinkedAction(compileAction, null), null);

		Assert.AreSame(compileAction, UBAExecutor.GetInnermostAction(mergedAction));
	}

	/// <summary>
	/// Checks that a compile action that no linked action wraps is given back unchanged
	/// </summary>
	[TestMethod]
	public void InnermostActionOfUnwrappedActionIsItself()
	{
		Action compileAction = new(ActionType.Compile);

		Assert.AreSame(compileAction, UBAExecutor.GetInnermostAction(compileAction));
	}

	/// <summary>
	/// Checks that a Win64 Development compile action with enabled artifacts is a cache check when a cache client is connected
	/// </summary>
	[TestMethod]
	public void CacheableActionIsCacheCheckWithCacheClient()
	{
		uint bucket = UBAExecutor.GetCacheBucket(new UnrealBuildAcceleratorConfig(), CreateCompileAction(ArtifactMode.Enabled), out _);

		Assert.IsTrue(UBAExecutor.IsCacheCheck(true, bucket));
	}

	/// <summary>
	/// Checks that a Win64 Development compile action with enabled artifacts is no cache check when no cache client is connected
	/// </summary>
	[TestMethod]
	public void CacheableActionIsNoCacheCheckWithoutCacheClient()
	{
		uint bucket = UBAExecutor.GetCacheBucket(new UnrealBuildAcceleratorConfig(), CreateCompileAction(ArtifactMode.Enabled), out _);

		Assert.IsFalse(UBAExecutor.IsCacheCheck(false, bucket));
	}

	/// <summary>
	/// Checks that a Win64 Development compile action without enabled artifacts is no cache check when a cache client is connected
	/// </summary>
	[TestMethod]
	public void UncacheableActionIsNoCacheCheckWithCacheClient()
	{
		uint bucket = UBAExecutor.GetCacheBucket(new UnrealBuildAcceleratorConfig(), CreateCompileAction(ArtifactMode.None), out _);

		Assert.IsFalse(UBAExecutor.IsCacheCheck(true, bucket));
	}

	/// <summary>
	/// Checks that a Win64 Development compile action without enabled artifacts is no cache check when no cache client is connected
	/// </summary>
	[TestMethod]
	public void UncacheableActionIsNoCacheCheckWithoutCacheClient()
	{
		uint bucket = UBAExecutor.GetCacheBucket(new UnrealBuildAcceleratorConfig(), CreateCompileAction(ArtifactMode.None), out _);

		Assert.IsFalse(UBAExecutor.IsCacheCheck(false, bucket));
	}

	/// <summary>
	/// Creates a compile action of a Win64 Development target
	/// </summary>
	/// <param name="artifactMode">Artifact mode of the action</param>
	/// <returns>The action, linked to the target</returns>
	static LinkedAction CreateCompileAction(ArtifactMode artifactMode) => new(new Action(ActionType.Compile) { ArtifactMode = artifactMode }, new TargetDescriptor(null, "Test", UnrealTargetPlatform.Win64, UnrealTargetConfiguration.Development, new UnrealArchitectures(UnrealArch.X64), null));
}
