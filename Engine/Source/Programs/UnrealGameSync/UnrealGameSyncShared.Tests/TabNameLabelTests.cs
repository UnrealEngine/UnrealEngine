// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Xunit;

namespace UnrealGameSync.Tests;

/// <summary>
/// Custom tab labels longer than the limit are cut and end in "...", and the full name must then be available as the tooltip.
/// </summary>
public class TabNameLabelTests
{
	[Fact]
	public void NameAtLimitIsKeptWithoutToolTip()
	{
		string name = new string('a', TabNameLabel.MaxLength);
		Assert.Equal(name, TabNameLabel.Shorten(name, out string? toolTip));
		Assert.Null(toolTip);
	}

	[Fact]
	public void NameOverLimitIsCutAndToolTipHasFullName()
	{
		string name = new string('a', TabNameLabel.MaxLength) + "b";
		Assert.Equal(new string('a', TabNameLabel.MaxLength) + "...", TabNameLabel.Shorten(name, out string? toolTip));
		Assert.Equal(name, toolTip);
	}

	[Fact]
	public void CutDoesNotSplitSurrogatePair()
	{
		// The emoji takes two UTF-16 units, at positions 24 and 25, so the cut must drop it whole.
		string name = new string('a', TabNameLabel.MaxLength - 1) + "\U0001F600" + "b";
		Assert.Equal(new string('a', TabNameLabel.MaxLength - 1) + "...", TabNameLabel.Shorten(name, out string? toolTip));
		Assert.Equal(name, toolTip);
	}

	[Fact]
	public void ShortNameIsKeptWithoutToolTip()
	{
		Assert.Equal("MyGame: Main", TabNameLabel.Shorten("MyGame: Main", out string? toolTip));
		Assert.Null(toolTip);
	}
}
