// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.IO;
using System.Reflection;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	/// <summary>
	/// Covers the leg-type contract (D-LC-9): <see cref="ILeg.ExecuteAsync"/> taking the journey folder and the package
	/// as plain parameters — the runner already holds both — alongside the relocated <see cref="IOutputWriter"/> and
	/// <see cref="LegResult"/>, the separate <see cref="ILegEditor"/> form contract, and <see cref="LegTypeAttribute"/> declaring a leg type's
	/// key on its class.
	/// </summary>
	public class LegContractTests
	{
		/// <summary>A leg type that only records what it was handed — the compiling proof of the contract's shape.</summary>
		[LegType("x")]
		sealed class ThrowawayLeg : ILeg
		{
			public bool Executed { get; private set; }
			public JsonNode? SeenConfig { get; private set; }
			public DirectoryReference? SeenJourneyDir { get; private set; }
			public TravelPackage? SeenPackage { get; private set; }
			public IFlightPlanContext? SeenContext { get; private set; }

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

		static BoardingPass MakePass() => new BoardingPass("pkg-1", "{\"stream\":\"//Project/Main\"}", "//Project/Main");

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
		public void An_executor_requires_no_form_or_observation_contract()
		{
			Assert.Empty(typeof(ILeg).GetInterfaces());
			Assert.Equal(nameof(ILeg.ExecuteAsync), Assert.Single(typeof(ILeg).GetMethods()).Name);
			Assert.False(typeof(INotifyPropertyChanged).IsAssignableFrom(typeof(ThrowawayLeg)));
			Assert.Equal(typeof(INotifyPropertyChanged), Assert.Single(typeof(ILegEditor).GetInterfaces()));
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
