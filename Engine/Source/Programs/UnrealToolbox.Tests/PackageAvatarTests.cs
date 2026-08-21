// Copyright Epic Games, Inc. All Rights Reserved.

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
			PackageAvatar avatar = PackageAvatar.For("fortnite-cine");

			Assert.Equal("FC", avatar.Initials);
			Assert.Equal(0, avatar.PaletteIndex);
		}

		[Fact]
		public void For_is_deterministic()
		{
			Assert.Equal(PackageAvatar.For("some-pass"), PackageAvatar.For("some-pass"));
		}
	}
}
