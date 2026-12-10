// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the legs a <see cref="BoardingPass"/> declares (D-LC-9): the single deploy leg that keeps a one-leg
	/// journey behaving identically, and <see cref="TravelPackage.Legs"/> being abstract like
	/// <see cref="TravelPackage.Facets"/> — a package type declares its own leg set rather than inheriting one.
	/// </summary>
	public class BoardingPassLegsTests
	{
		[Fact]
		public void Boarding_pass_declares_exactly_one_deploy_leg()
		{
			BoardingPass pass = new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main");

			DeclaredLeg leg = Assert.Single(pass.Legs);
			Assert.Equal("deploy", leg.Type);
			Assert.Equal("deploy", leg.Id);
			Assert.Empty(leg.DependsOn);

			// The deploy leg declares no config — "no config" is null, never an empty JSON object.
			Assert.Null(leg.Config);
		}

		[Fact]
		public void Travel_package_declares_its_own_legs_and_facets()
		{
			PropertyInfo legs = typeof(TravelPackage).GetProperty(nameof(TravelPackage.Legs))!;
			PropertyInfo facets = typeof(TravelPackage).GetProperty(nameof(TravelPackage.Facets))!;

			Assert.True(legs.GetMethod!.IsAbstract);
			Assert.True(facets.GetMethod!.IsAbstract);
		}
	}
}
