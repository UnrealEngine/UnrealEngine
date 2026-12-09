// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>When the UBA Cloud coordinator stops launching helpers that never answer. No network.</summary>
[TestClass]
public sealed class UbaCloudUnreachableStopTests
{
	/// <summary>Launching stops once a full wave of MaxHelpers was given up in a row, and not before.</summary>
	[TestMethod]
	public void StopsAfterAFullWaveNeverAnswered()
	{
		Assert.IsFalse(UBAAgentCoordinatorCloud.IsUnreachableStop(0, 8));
		Assert.IsFalse(UBAAgentCoordinatorCloud.IsUnreachableStop(7, 8));
		Assert.IsTrue(UBAAgentCoordinatorCloud.IsUnreachableStop(8, 8));
		Assert.IsTrue(UBAAgentCoordinatorCloud.IsUnreachableStop(9, 8));
	}

	/// <summary>A MaxHelpers of zero or less still stops after one helper that never answered.</summary>
	[TestMethod]
	public void StopsAfterOneWhenMaxHelpersIsNotPositive()
	{
		Assert.IsFalse(UBAAgentCoordinatorCloud.IsUnreachableStop(0, 0));
		Assert.IsTrue(UBAAgentCoordinatorCloud.IsUnreachableStop(1, 0));
	}
}
