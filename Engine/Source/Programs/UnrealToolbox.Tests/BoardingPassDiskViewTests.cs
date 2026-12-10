// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class BoardingPassDiskViewTests
	{
		[Fact]
		public void Drive_enumeration_IO_failure_produces_an_empty_disk_list()
		{
			AssertEnumerationFailureIsEmpty(new IOException("Drive enumeration failed."));
		}

		[Fact]
		public void Drive_enumeration_access_failure_produces_an_empty_disk_list()
		{
			AssertEnumerationFailureIsEmpty(new UnauthorizedAccessException("Drive enumeration denied."));
		}

		static void AssertEnumerationFailureIsEmpty(Exception failure)
		{
			IReadOnlyList<DiskUsageRowViewModel> rows = BoardingPassDiskView.EnumerateFixedDrives(null, () => throw failure);

			Assert.Empty(rows);
		}
	}
}
