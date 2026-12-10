// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the leg registry (D-LC-9): a package's declared legs resolve to registered <see cref="ILeg"/> instances by
	/// exact <see cref="LegTypeAttribute"/> key — read off the already-constructed instance's type, never by scanning —
	/// each paired with the declaration it came from, with a duplicate key failing the build and an unimplemented declared
	/// type failing resolution, both loudly.
	/// </summary>
	public class LegRegistryTests
	{
		/// <summary>A leg type that does nothing — only its <c>[LegType]</c> key matters to the registry.</summary>
		abstract class FakeLeg : ILeg
		{
			public Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
				=> Task.FromResult(LegResult.Completed);
		}

		[LegType("deploy")]
		sealed class FakeDeployLeg : FakeLeg
		{
		}

		[LegType("lore")]
		sealed class FakeLoreLeg : FakeLeg
		{
		}

		/// <summary>A second leg type claiming a key another already declares — the registration bug the build catches.</summary>
		[LegType("deploy")]
		sealed class FakeRivalDeployLeg : FakeLeg
		{
		}

		/// <summary>A registered leg type with no key at all — nothing a package declares could ever name it.</summary>
		sealed class FakeUntaggedLeg : FakeLeg
		{
		}

		static DeclaredLeg Declared(string type) => Declared(type, type);

		static DeclaredLeg Declared(string type, string id) => new DeclaredLeg(type, id, Array.Empty<string>(), null);

		[Fact]
		public void A_declared_type_resolves_to_the_instance_whose_class_declares_that_key()
		{
			FakeDeployLeg deploy = new FakeDeployLeg();
			FakeLoreLeg lore = new FakeLoreLeg();
			LegRegistry registry = LegRegistry.Build(new ILeg[] { deploy, lore });

			// Keyed off each instance's own [LegType], so the interface reference the registry holds is irrelevant.
			Assert.Same(lore, Assert.Single(registry.Resolve(new[] { Declared("lore") })).Instance);
			Assert.Same(deploy, Assert.Single(registry.Resolve(new[] { Declared("deploy") })).Instance);
		}

		[Fact]
		public void Declared_legs_resolve_one_per_entry_in_declaration_order()
		{
			FakeDeployLeg deploy = new FakeDeployLeg();
			FakeLoreLeg lore = new FakeLoreLeg();
			LegRegistry registry = LegRegistry.Build(new ILeg[] { deploy, lore });

			IReadOnlyList<ResolvedLeg> resolved = registry.Resolve(new[] { Declared("lore"), Declared("deploy") });

			Assert.Equal(new ILeg[] { lore, deploy }, resolved.Select(leg => leg.Instance));
		}

		[Fact]
		public void Each_resolved_leg_carries_the_declaration_it_came_from()
		{
			FakeDeployLeg deploy = new FakeDeployLeg();
			FakeLoreLeg lore = new FakeLoreLeg();
			LegRegistry registry = LegRegistry.Build(new ILeg[] { deploy, lore });
			DeclaredLeg declaredLore = Declared("lore", "lore-first");
			DeclaredLeg declaredDeploy = Declared("deploy", "deploy-second");

			IReadOnlyList<ResolvedLeg> resolved = registry.Resolve(new[] { declaredLore, declaredDeploy });

			// Resolution is where a declaration and its instance are both known, so it pairs them here — nothing
			// downstream has to re-correlate the two lists by position (its id and DependsOn drive execution order).
			Assert.Same(declaredLore, resolved[0].Declaration);
			Assert.Same(lore, resolved[0].Instance);
			Assert.Same(declaredDeploy, resolved[1].Declaration);
			Assert.Same(deploy, resolved[1].Instance);
		}

		[Fact]
		public void Two_leg_types_sharing_a_key_fail_the_build_naming_both()
		{
			LegRegistrationException ex = Assert.Throws<LegRegistrationException>(
				() => LegRegistry.Build(new ILeg[] { new FakeDeployLeg(), new FakeRivalDeployLeg() }));

			// The message must name the contested key and both claimants — first-match ordering would hide one of them.
			Assert.Contains("'deploy'", ex.Message);
			Assert.Contains(typeof(FakeDeployLeg).FullName!, ex.Message);
			Assert.Contains(typeof(FakeRivalDeployLeg).FullName!, ex.Message);
		}

		[Fact]
		public void A_leg_type_with_no_key_fails_the_build_naming_it()
		{
			LegRegistrationException ex = Assert.Throws<LegRegistrationException>(
				() => LegRegistry.Build(new ILeg[] { new FakeDeployLeg(), new FakeUntaggedLeg() }));

			Assert.Contains(typeof(FakeUntaggedLeg).FullName!, ex.Message);
			Assert.Contains("[LegType]", ex.Message);
		}

		[Fact]
		public void A_declared_type_with_no_registered_leg_fails_resolution_naming_the_type()
		{
			LegRegistry registry = LegRegistry.Build(new ILeg[] { new FakeDeployLeg() });

			LegTypeNotRegisteredException ex = Assert.Throws<LegTypeNotRegisteredException>(
				() => registry.Resolve(new[] { Declared("deploy"), Declared("lore") }));

			Assert.Equal("lore", ex.Type);
			Assert.Contains("'lore'", ex.Message);
		}

		[Fact]
		public void A_declared_type_matches_its_key_exactly()
		{
			LegRegistry registry = LegRegistry.Build(new ILeg[] { new FakeDeployLeg() });

			// The mapping is exact and 1:1 (D-LC-9): a near-miss is an unimplemented type, not a loose match.
			Assert.Throws<LegTypeNotRegisteredException>(() => registry.Resolve(new[] { Declared("Deploy") }));
		}

		[Fact]
		public void A_package_declaring_no_legs_resolves_to_no_legs()
		{
			LegRegistry registry = LegRegistry.Build(new ILeg[] { new FakeDeployLeg() });

			Assert.Empty(registry.Resolve(Array.Empty<DeclaredLeg>()));
		}

		[Fact]
		public void Two_entries_declaring_one_type_fail_resolution_naming_both_entries_and_the_type()
		{
			LegRegistry registry = LegRegistry.Build(new ILeg[] { new FakeDeployLeg() });

			// The type's one registered instance cannot serve two entries: aliasing it would run one leg twice and share
			// its form section between both, so the declaration fails the same way a duplicate registration does.
			DuplicateDeclaredLegException ex = Assert.Throws<DuplicateDeclaredLegException>(
				() => registry.Resolve(new[] { Declared("deploy", "deploy-main"), Declared("deploy", "deploy-again") }));

			Assert.Contains("'deploy-main'", ex.Message);
			Assert.Contains("'deploy-again'", ex.Message);
			Assert.Contains("'deploy'", ex.Message);
		}

		[Fact]
		public void A_plugin_registering_no_leg_types_builds_an_empty_registry_that_resolves_nothing()
		{
			LegRegistry registry = LegRegistry.Build(Array.Empty<ILeg>());

			Assert.Empty(registry.Resolve(Array.Empty<DeclaredLeg>()));
			Assert.Throws<LegTypeNotRegisteredException>(() => registry.Resolve(new[] { Declared("deploy") }));
		}
	}
}
