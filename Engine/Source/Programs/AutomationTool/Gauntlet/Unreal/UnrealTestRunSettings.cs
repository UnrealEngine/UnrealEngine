// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using UnrealBuildTool;

namespace Gauntlet
{
	/// <summary>
	/// Typed inputs for one Gauntlet run of Unreal tests: what the RunUnreal command reads from its command line.
	/// ToArguments() turns them into the arguments RunUnreal would get, so a run started from C# and one started
	/// with RunUnreal on the command line parse the same.
	/// </summary>
	public sealed class UnrealTestRunSettings
	{
		/// <summary>
		/// Arguments the typed settings own. A test argument may not set them too.
		/// </summary>
		static readonly string[] TypedArgumentNames = { "project", "build", "builds", "test", "tests", "platform", "configuration", "maxduration", "unattended", "verbose", "veryverbose", "gauntlet.verbose", "gauntlet.veryverbose", "nullrhi" };

		/// <summary>
		/// The project: its name or the path to its .uproject, relative to the root directory or absolute (-project=).
		/// </summary>
		public required string Project { get; init; }

		/// <summary>
		/// The build to test: "Editor" for the editor of this workspace, or a path to a build (-build=).
		/// </summary>
		public required string Build { get; init; }

		/// <summary>
		/// The Gauntlet tests to run, e.g. UE.EditorAutomation (-test=, once each). Each may carry its own parameters,
		/// as in Name(Param1,Param2=Value).
		/// </summary>
		public required IReadOnlyList<string> Tests { get; init; }

		/// <summary>
		/// The platform to test on (-platform=). Null: the host platform.
		/// </summary>
		public UnrealTargetPlatform? Platform { get; init; }

		/// <summary>
		/// The configuration to test (-configuration=). Null: Development.
		/// </summary>
		public UnrealTargetConfiguration? Configuration { get; init; }

		/// <summary>
		/// The longest a test may run, in seconds (-maxduration=). Null: the test's default.
		/// </summary>
		public int? MaxDuration { get; init; }

		/// <summary>
		/// Run the roles unattended (-unattended).
		/// </summary>
		public bool Unattended { get; init; }

		/// <summary>
		/// Verbose Gauntlet logging (-verbose).
		/// </summary>
		public bool Verbose { get; init; }

		/// <summary>
		/// Very verbose Gauntlet logging (-veryverbose).
		/// </summary>
		public bool VeryVerbose { get; init; }

		/// <summary>
		/// Run the roles with the null RHI (-nullrhi).
		/// </summary>
		public bool NullRHI { get; init; }

		/// <summary>
		/// Further arguments, passed through to Gauntlet and the tests as they are, e.g. RunTest=Group:Foo or RHIValidation.
		/// One argument each, with or without its leading dash and without quotes: a value may hold spaces.
		/// </summary>
		public IReadOnlyList<string> TestArguments { get; init; } = Array.Empty<string>();

		/// <summary>
		/// The arguments RunUnreal would get for these settings: without leading dashes, the typed ones first, then the
		/// test arguments in their order.
		/// </summary>
		/// <exception cref="ArgumentException">A setting is missing, or a test argument sets a typed setting.</exception>
		public IReadOnlyList<string> ToArguments()
		{
			if (string.IsNullOrWhiteSpace(Project))
			{
				throw new ArgumentException("A project is required.", nameof(Project));
			}
			if (string.IsNullOrWhiteSpace(Build))
			{
				throw new ArgumentException("A build is required.", nameof(Build));
			}
			if (Tests == null || Tests.Count == 0 || Tests.Any(Test => string.IsNullOrWhiteSpace(Test) || Test.Trim(',', ' ').Length == 0))
			{
				throw new ArgumentException("At least one test is required, and no test may be empty.", nameof(Tests));
			}
			if (MaxDuration.HasValue && MaxDuration.Value <= 0)
			{
				throw new ArgumentException("The maximum duration must be positive.", nameof(MaxDuration));
			}

			List<string> Arguments = new List<string>();
			Arguments.Add($"project={Project}");
			Arguments.Add($"build={Build}");
			Arguments.AddRange(Tests.Select(Test => $"test={Test}"));
			if (Platform.HasValue)
			{
				Arguments.Add($"platform={Platform.Value}");
			}
			if (Configuration.HasValue)
			{
				Arguments.Add($"configuration={Configuration.Value}");
			}
			if (MaxDuration.HasValue)
			{
				Arguments.Add($"maxduration={MaxDuration.Value}");
			}
			if (Unattended)
			{
				Arguments.Add("unattended");
			}
			if (Verbose)
			{
				Arguments.Add("verbose");
			}
			if (VeryVerbose)
			{
				Arguments.Add("veryverbose");
			}
			if (NullRHI)
			{
				Arguments.Add("nullrhi");
			}

			foreach (string TestArgument in TestArguments ?? Array.Empty<string>())
			{
				string Argument = NormalizeTestArgument(TestArgument);
				string Name = Argument.Split('=', 2)[0];
				if (TypedArgumentNames.Contains(Name, StringComparer.OrdinalIgnoreCase))
				{
					throw new ArgumentException($"The test argument '{TestArgument}' sets {Name}, which has a typed setting: use that instead.", nameof(TestArguments));
				}
				Arguments.Add(Argument);
			}

			return Arguments;
		}

		static string NormalizeTestArgument(string TestArgument)
		{
			string Argument = TestArgument?.Trim() ?? string.Empty;
			// Gauntlet and UAT each strip a leading dash, so strip them all before checking the name.
			Argument = Argument.TrimStart('-');
			if (Argument.Length == 0 || Argument.StartsWith('='))
			{
				throw new ArgumentException($"The test argument '{TestArgument}' is empty or has no name.", nameof(TestArguments));
			}
			return Argument;
		}
	}
}
