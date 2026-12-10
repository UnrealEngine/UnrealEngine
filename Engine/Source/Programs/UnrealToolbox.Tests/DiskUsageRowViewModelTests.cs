// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the pure logic behind the boarding-pass disk-space view: <see cref="ByteSize"/> formatting and
	/// <see cref="DiskUsageRowViewModel"/> fractions/tooltips (drive enumeration itself lives in the view).
	/// </summary>
	public class DiskUsageRowViewModelTests
	{
		[Theory]
		[InlineData(0L, "0 B")]
		[InlineData(1023L, "1023 B")]
		[InlineData(1024L, "1 KB")]
		[InlineData(1030792151040L, "960 GB")]   // the sample builtbytes
		public void ByteSize_formats_readable(long bytes, string expected)
		{
			Assert.Equal(expected, ByteSize.Format(bytes));
		}

		[Fact]
		public void Used_and_free_fractions_split_the_drive()
		{
			DiskUsageRowViewModel row = new DiskUsageRowViewModel("C:", totalBytes: 1000, freeBytes: 400, requiredBytes: null);

			Assert.Equal(0.6, row.UsedFraction, 5);
			Assert.Equal(0.4, row.FreeFraction, 5);
			Assert.False(row.HasRequired);
			Assert.Equal(0.0, row.RequiredFraction, 5);
		}

		[Fact]
		public void Required_fraction_present_when_builtbytes_supplied()
		{
			DiskUsageRowViewModel row = new DiskUsageRowViewModel("C:", 1000, 400, requiredBytes: 300);

			Assert.True(row.HasRequired);
			Assert.Equal(0.3, row.RequiredFraction, 5);
		}

		[Fact]
		public void Required_fraction_clamps_but_tooltip_shows_true_percent()
		{
			DiskUsageRowViewModel row = new DiskUsageRowViewModel("C:", 1000, 0, requiredBytes: 1500);

			Assert.Equal(1.0, row.RequiredFraction, 5);          // clamped for the bar
			Assert.Contains("150%", row.RequiredTooltip);        // true figure in the tooltip
		}

		[Theory]
		[InlineData(new object?[] { null })]
		[InlineData(0L)]
		public void No_required_when_builtbytes_absent_or_zero(long? builtBytes)
		{
			DiskUsageRowViewModel row = new DiskUsageRowViewModel("C:", 1000, 400, builtBytes);

			Assert.False(row.HasRequired);
			Assert.Equal("", row.RequiredTooltip);
		}
	}
}
