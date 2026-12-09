// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace UnrealBuildTool.Tests;

/// <summary>The GCP orphan sweep's choice of helpers. No network.</summary>
[TestClass]
public sealed class UbaCloudGcpSweepTests
{
	/// <summary>An expired helper is swept in every state, a powered-off (TERMINATED) one included; unexpired ones are kept.</summary>
	[TestMethod]
	public void ExpiredHelpersIncludePoweredOffOnes()
	{
		DateTime now = new(2026, 11, 5, 12, 0, 0, DateTimeKind.Utc);
		List<UbaCloudHelper> helpers =
		[
			new() { Id = "running-expired", State = UbaCloudHelperState.Running, ExpiresUtc = now.AddMinutes(-1) },
			new() { Id = "off-expired", State = UbaCloudHelperState.Terminated, ExpiresUtc = now.AddMinutes(-1) },
			new() { Id = "running-live", State = UbaCloudHelperState.Running, ExpiresUtc = now.AddMinutes(30) },
			new() { Id = "no-expiry", State = UbaCloudHelperState.Terminated },
		];
		List<UbaCloudHelper> expired = UbaCloudGcpProvider.ExpiredHelpers(helpers, now);
		Assert.IsTrue(expired.ConvertAll(h => h.Id).SequenceEqual(["running-expired", "off-expired"]));
	}
}
