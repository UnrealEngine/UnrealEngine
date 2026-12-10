// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Pins <see cref="PackageAvatar.For"/> to a known identifier => (initials, palette index) pair. The hash + palette
	/// logic was moved out of <c>CatalogEntryViewModel</c> into the shared atom; this guards against any drift (a
	/// changed seed/prime/modulus or initials rule) that would recolour existing catalog avatars.
	/// </summary>
	public class PackageAvatarTests
	{
		[Fact]
		public void For_pins_the_initials_and_palette_index()
		{
			PackageAvatar avatar = PackageAvatar.For("sample-cine");

			Assert.Equal("SC", avatar.Initials);
			Assert.Equal(3, avatar.PaletteIndex);
		}

		[Fact]
		public void For_is_deterministic()
		{
			Assert.Equal(PackageAvatar.For("some-pass"), PackageAvatar.For("some-pass"));
		}
	}
}
