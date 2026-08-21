// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using CommunityToolkit.Mvvm.ComponentModel;
using EpicGames.Core;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the leg-type contract (D-LC-9): <see cref="ILeg.ExecuteAsync"/> taking the journey folder and the package
	/// as plain parameters — the runner already holds both — alongside the relocated <see cref="IOutputWriter"/> and
	/// <see cref="LegResult"/>, the form half the flight plan composes against (<see cref="ILeg.IsValid"/> /
	/// <see cref="ILeg.SeedContext"/> on the same instance), and <see cref="LegTypeAttribute"/> declaring a leg type's
	/// key on its class.
	/// </summary>
	public class LegContractTests
	{
		/// <summary>A leg type that only records what it was handed — the compiling proof of the contract's shape.</summary>
		[LegType("x")]
		sealed class ThrowawayLeg : ObservableObject, ILeg
		{
			public bool Executed { get; private set; }
			public JsonNode? SeenConfig { get; private set; }
			public DirectoryReference? SeenJourneyDir { get; private set; }
			public TravelPackage? SeenPackage { get; private set; }
			public IFlightPlanContext? SeenContext { get; private set; }
			public IFlightPlanContext? SeededContext { get; private set; }

			public bool IsValid => true;

			public void SeedContext(IFlightPlanContext context) => SeededContext = context;

			public Task<LegResult> ExecuteAsync(JsonNode? config, DirectoryReference journeyDir, TravelPackage package, IFlightPlanContext context, IOutputWriter output, CancellationToken ct)
			{
				Executed = true;
				SeenConfig = config;
				SeenJourneyDir = journeyDir;
				SeenPackage = package;
				SeenContext = context;
				output.Write(new OutputLine("deploying", OutputSource.StdOut));
				return Task.FromResult(LegResult.Completed);
			}
		}

		sealed class CollectingOutputWriter : IOutputWriter
		{
			public List<OutputLine> Lines { get; } = new List<OutputLine>();

			public void Write(OutputLine line) => Lines.Add(line);
		}

		static BoardingPass MakePass() => new BoardingPass("pkg-1", "{\"stream\":\"//Fortnite/Main\"}", "//Fortnite/Main");

		[Fact]
		public async Task A_leg_receives_the_declared_config_journey_folder_package_and_context()
		{
			ThrowawayLeg leg = new ThrowawayLeg();
			JsonNode config = JsonNode.Parse("{\"mode\":\"full\"}")!;
			DirectoryReference journeyDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "uc-leg-contract"));
			BoardingPass pass = MakePass();
			IFlightPlanContext context = new FlightPlanContext();
			CollectingOutputWriter output = new CollectingOutputWriter();

			LegResult result = await ((ILeg)leg).ExecuteAsync(config, journeyDir, pass, context, output, CancellationToken.None);

			Assert.Equal(LegResult.Completed, result);
			Assert.Same(config, leg.SeenConfig);
			Assert.Equal(journeyDir, leg.SeenJourneyDir);
			Assert.Same(pass, leg.SeenPackage);
			Assert.Same(context, leg.SeenContext);
			Assert.Equal(new OutputLine("deploying", OutputSource.StdOut), Assert.Single(output.Lines));
		}

		[Fact]
		public async Task A_leg_declaring_no_config_receives_null()
		{
			ThrowawayLeg leg = new ThrowawayLeg();
			DeclaredLeg declared = Assert.Single(MakePass().Legs);

			await ((ILeg)leg).ExecuteAsync(
				declared.Config,
				new DirectoryReference(Path.Combine(Path.GetTempPath(), "uc-leg-contract")),
				MakePass(),
				new FlightPlanContext(),
				new CollectingOutputWriter(),
				CancellationToken.None);

			Assert.True(leg.Executed);
			Assert.Null(leg.SeenConfig);
		}

		[Fact]
		public void Execute_takes_the_journey_folder_and_package_as_plain_parameters()
		{
			MethodInfo execute = typeof(ILeg).GetMethod(nameof(ILeg.ExecuteAsync))!;

			Assert.Equal(typeof(Task<LegResult>), execute.ReturnType);
			Assert.Equal(
				new[]
				{
					typeof(JsonNode),
					typeof(DirectoryReference),
					typeof(TravelPackage),
					typeof(IFlightPlanContext),
					typeof(IOutputWriter),
					typeof(CancellationToken),
				},
				Array.ConvertAll(execute.GetParameters(), parameter => parameter.ParameterType));
		}

		[Fact]
		public void The_leg_contract_is_the_form_half_plus_executing()
		{
			// One instance carries both halves (D-LC-9): the flight plan reads IsValid and calls SeedContext on the very
			// instance the runner later executes. The key lives solely on [LegType], mirroring [AppStorageId] — no
			// parallel instance property to disagree with it.
			Assert.Equal(
				new[] { nameof(ILeg.ExecuteAsync), nameof(ILeg.IsValid), nameof(ILeg.SeedContext) },
				typeof(ILeg).GetMembers()
					.Where(member => member is not MethodInfo { IsSpecialName: true })
					.Select(member => member.Name)
					.OrderBy(name => name, StringComparer.Ordinal)
					.ToArray());
		}

		[Fact]
		public void A_leg_is_observable_so_the_flight_plan_tracks_its_validity()
		{
			// The form section a leg *is* has to announce its own validity changing; the flight plan subscribes to every
			// section rather than probing which ones happen to be observable.
			Assert.Equal(typeof(INotifyPropertyChanged), Assert.Single(typeof(ILeg).GetInterfaces()));
		}

		[Fact]
		public void A_leg_is_seeded_with_the_flight_plans_context_at_confirm()
		{
			ThrowawayLeg leg = new ThrowawayLeg();
			IFlightPlanContext context = new FlightPlanContext();

			((ILeg)leg).SeedContext(context);

			Assert.Same(context, leg.SeededContext);
		}

		[Fact]
		public void The_leg_type_attribute_supplies_the_key_off_the_class()
		{
			LegTypeAttribute attribute = typeof(ThrowawayLeg).GetCustomAttribute<LegTypeAttribute>()!;

			Assert.Equal("x", attribute.Type);
		}

		[Fact]
		public void The_leg_type_attribute_applies_once_to_a_class()
		{
			AttributeUsageAttribute usage = typeof(LegTypeAttribute).GetCustomAttribute<AttributeUsageAttribute>()!;

			Assert.Equal(AttributeTargets.Class, usage.ValidOn);
			Assert.False(usage.AllowMultiple);
		}
	}
}
