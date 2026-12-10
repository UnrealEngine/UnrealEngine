// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.IO;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class OnboardInputPreparationTests
	{
		const string Ticket = """
			{"version":"v0.02","stream":"//Fixture/Main","parameters":{
			 "--name":{"type":"string","label":"Name","default":"$(user)","required":true},
			 "--jobs":{"type":"number","label":"Jobs","default":2},
			 "--flavor":{"type":"combobox","label":"Flavor","default":1,"options":[
			  {"value":1,"label":"Standard"},{"value":2,"label":"Unavailable","disabled":true}]}}}
			""";

		[Fact]
		public async Task Discovery_reports_declared_defaults_sources_and_typed_options_then_retains_them()
		{
			Fixture fixture = new Fixture();
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(new OnboardInputDraft(Parse())
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Root] = fixture.Root },
				Replacements = new Dictionary<string, string?> { ["user"] = "replaced-user" },
			}, CancellationToken.None);
			Assert.Equal(new ParameterText("$(user)"), Field(description, "--name").Default);
			Assert.Equal(new ParameterText("replaced-user"), Field(description, "--name").EffectiveValue);
			Assert.Equal(OnboardInputSource.Package, Field(description, "--name").Source);
			Assert.Equal(OnboardInputSource.ExplicitInput, Field(description, OnboardInputNames.Root).Source);
			Assert.Null(Field(description, OnboardInputNames.Root).Default);
			Assert.Equal(BoardingPassParameterType.Number, Field(description, "--jobs").Type);
			Assert.True(Field(description, "--flavor").Options[1].Disabled);
			Assert.True(Field(description, OnboardInputNames.Stream).Derived);
			string? tool = description.Draft.Values[OnboardInputNames.ToolId];
			fixture.Settings.Current.DeployToolId = "changed-setting";
			Dictionary<string, string?> edited = new Dictionary<string, string?>(description.Draft.Values)
			{
				[OnboardInputNames.Root] = Path.Combine(fixture.Root, "edited"),
			};
			OnboardInputDescription again = await fixture.Inputs.DescribeAsync(description.Draft with { Values = edited }, CancellationToken.None);
			Assert.Equal(tool, again.Draft.Values[OnboardInputNames.ToolId]);
			Assert.Equal(OnboardInputSource.ExplicitInput, Field(again, OnboardInputNames.Root).Source);
			Assert.Same(description.Draft.Package, again.Draft.Package);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Workspace_suggestions_prefer_existing_workspace_drives_then_non_system_free_space_and_retain_discovered_values(bool existingWorkspace)
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows drive-letter roots.");
			OnboardDrive[] drives =
			{
				new OnboardDrive(Path.GetPathRoot(Environment.SystemDirectory)!, 9000),
				new OnboardDrive("Y:/", 200),
				new OnboardDrive("Z:/", 800),
			};
			Fixture fixture = new Fixture(drives, new EnvironmentBoundary("unrelated-existing-workspace"));
			if (existingWorkspace)
			{
				fixture.Workspaces.Workspaces = new[] { new P4Workspace("existing-client", "Y:/p4/Existing", "//Fixture/Main") };
			}
			OnboardInputDraft fresh = new OnboardInputDraft(new BoardingPass("Release BR", "{}", "//Fixture/Release-44.00"));

			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(fresh, CancellationToken.None);

			string client = Assert.IsType<ParameterText>(Field(description, OnboardInputNames.Client).EffectiveValue).Value;
			string root = Assert.IsType<ParameterText>(Field(description, OnboardInputNames.Root).EffectiveValue).Value;
			Assert.StartsWith($"fixture-user_{OnboardWorkspaceSuggestion.NamePart(Environment.MachineName)}_Fixture-Release-44.00_", client);
			Assert.NotEqual("unrelated-existing-workspace", client);
			Assert.NotEqual("existing-client", client);
			Assert.StartsWith(Path.Combine(existingWorkspace ? "Y:/" : "Z:/", "Workspaces", "Fixture-Release-44.00_"), root);
			Assert.Equal(OnboardInputSource.WorkspaceSuggestion, Field(description, OnboardInputNames.Client).Source);
			Assert.Equal(OnboardInputSource.WorkspaceSuggestion, Field(description, OnboardInputNames.Root).Source);
			Assert.Null(Field(description, OnboardInputNames.Client).Error);
			Assert.Null(Field(description, OnboardInputNames.Root).Error);

			OnboardInputDescription another = await fixture.Inputs.DescribeAsync(fresh, CancellationToken.None);
			Assert.NotEqual(client, another.Draft.Values[OnboardInputNames.Client]);
			Assert.NotEqual(root, another.Draft.Values[OnboardInputNames.Root]);
			OnboardInputDescription retained = await fixture.Inputs.DescribeAsync(description.Draft, CancellationToken.None);
			Assert.Equal(client, retained.Draft.Values[OnboardInputNames.Client]);
			Assert.Equal(root, retained.Draft.Values[OnboardInputNames.Root]);
			Assert.False(Directory.Exists(root));
			Assert.False(Directory.Exists(fixture.Root));
			Assert.Equal(0, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Theory]
		[InlineData("chosen-client", "X:/chosen-root")]
		[InlineData(null, null)]
		[InlineData("", "")]
		public async Task Discovery_preserves_explicit_workspace_values_including_null_and_empty_strings(string? client, string? root)
		{
			Fixture fixture = new Fixture(new[] { new OnboardDrive("Z:/", 800) });
			OnboardInputDraft draft = new OnboardInputDraft(Parse())
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Client] = client, [OnboardInputNames.Root] = root },
			};

			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(draft, CancellationToken.None);

			Assert.Equal(client, description.Draft.Values[OnboardInputNames.Client]);
			Assert.Equal(root, description.Draft.Values[OnboardInputNames.Root]);
			Assert.Equal(OnboardInputSource.ExplicitInput, Field(description, OnboardInputNames.Client).Source);
			Assert.Equal(OnboardInputSource.ExplicitInput, Field(description, OnboardInputNames.Root).Source);
			Assert.Equal(client == null ? null : new ParameterText(client), Field(description, OnboardInputNames.Client).EffectiveValue);
			Assert.Equal(root == null ? null : new ParameterText(root), Field(description, OnboardInputNames.Root).EffectiveValue);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Fact]
		public async Task Missing_drive_information_reports_a_root_requirement_and_accepts_manual_input()
		{
			Fixture fixture = new Fixture(Array.Empty<OnboardDrive>());
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(
				new OnboardInputDraft(new BoardingPass("***", "{}", "")), CancellationToken.None);
			string client = Assert.IsType<ParameterText>(Field(description, OnboardInputNames.Client).EffectiveValue).Value;
			Assert.StartsWith($"fixture-user_{OnboardWorkspaceSuggestion.NamePart(Environment.MachineName)}_Workspace_", client);
			Assert.Null(Field(description, OnboardInputNames.Root).EffectiveValue);
			Assert.Equal("Enter a workspace root folder.", Field(description, OnboardInputNames.Root).Error);
			OnboardPreparationResult missing = await fixture.Inputs.PrepareAsync(fixture, description.Draft, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.InputRequired, missing.Status);
			Assert.Contains(missing.Requirements, requirement => requirement.Fields.Contains(OnboardInputNames.Root));

			OnboardPreparationResult ready = await fixture.Inputs.PrepareAsync(fixture, description.Draft with
			{
				Values = new Dictionary<string, string?>(description.Draft.Values) { [OnboardInputNames.Root] = fixture.Root },
			}, CancellationToken.None);

			Assert.Equal(OnboardPreparationStatus.Ready, ready.Status);
			Assert.Equal(fixture.Root, Assert.IsType<PreparedOnboardOperation>(ready.Prepared).Inputs.Get<string>(DeployLeg.RootKey));
			Assert.Equal(OnboardInputSource.ExplicitInput, Field(ready.Description, OnboardInputNames.Root).Source);
			Assert.False(Directory.Exists(fixture.Root));
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Fact]
		public async Task Failed_workspace_listing_reports_a_prerequisite_and_falls_back_to_free_space()
		{
			Assert.SkipUnless(OperatingSystem.IsWindows(), "Uses Windows drive-letter roots.");
			Fixture fixture = new Fixture(new[] { new OnboardDrive("Y:/", 200), new OnboardDrive("Z:/", 800) });
			fixture.Workspaces.ListFailure = new IOException("workspace listing unavailable");

			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(new OnboardInputDraft(Parse()), CancellationToken.None);

			string root = Assert.IsType<ParameterText>(Field(description, OnboardInputNames.Root).EffectiveValue).Value;
			Assert.StartsWith(Path.Combine("Z:/", "Workspaces"), root);
			Assert.Equal(OnboardInputSource.WorkspaceSuggestion, Field(description, OnboardInputNames.Root).Source);
			OnboardRequirement requirement = Assert.Single(description.Requirements);
			Assert.Equal(OnboardRequirementKind.Prerequisite, requirement.Kind);
			Assert.Equal("Perforce", requirement.Service);
			Assert.Contains(OnboardInputNames.Workspace, requirement.Fields);
			Assert.False(string.IsNullOrWhiteSpace(requirement.Message));
			Assert.Equal(0, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
			Assert.False(Directory.Exists(root));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Partial_answers_after_discovery_restore_declared_defaults_and_accept_the_described_values(bool previousAnswers)
		{
			const string ticket = """
				{"version":"v0.02","stream":"//Fixture/Main","parameters":{
				 "--required":{"type":"string","label":"Required default","default":"required-default","required":true},
				 "--optional":{"type":"string","label":"Optional default","default":"optional-default"},
				 "--substituted":{"type":"string","label":"Substituted default","default":"$(user)","required":true},
				 "--answer":{"type":"string","label":"Answer","required":true}}}
				""";
			Fixture fixture = new Fixture();
			OnboardFormTestCoordinator coordinator = new OnboardFormTestCoordinator(fixture.Inputs);
			OnboardInputDescription description = await coordinator.DescribeInputsAsync(fixture.Draft() with
			{
				Package = Parse(ticket),
				Parameters = previousAnswers ? new Dictionary<string, BoardingPassParameterValue?>
				{
					["--required"] = new ParameterText("previous-answer"),
					["--optional"] = new ParameterText("previous-optional"),
					["--substituted"] = new ParameterText("previous-substitution"),
				} : new Dictionary<string, BoardingPassParameterValue?>(),
				Replacements = new Dictionary<string, string?> { ["user"] = "resolved-user" },
			}, CancellationToken.None);
			Assert.Null(Field(description, "--answer").EffectiveValue);
			Assert.Equal(previousAnswers ? OnboardInputSource.ExplicitInput : OnboardInputSource.Package, Field(description, "--required").Source);
			Assert.Equal(new ParameterText(previousAnswers ? "previous-substitution" : "resolved-user"), Field(description, "--substituted").EffectiveValue);
			OnboardInputDraft answered = description.Draft with
			{
				Parameters = new Dictionary<string, BoardingPassParameterValue?> { ["--answer"] = new ParameterText("new-answer") },
			};
			OnboardInputDescription effective = await coordinator.DescribeInputsAsync(answered, CancellationToken.None);
			Assert.Equal(new ParameterText("required-default"), Field(effective, "--required").EffectiveValue);
			Assert.Equal(new ParameterText("optional-default"), Field(effective, "--optional").EffectiveValue);
			Assert.Equal(new ParameterText("resolved-user"), Field(effective, "--substituted").EffectiveValue);
			Assert.Equal(new ParameterText("new-answer"), Field(effective, "--answer").EffectiveValue);
			Assert.Equal(OnboardInputSource.Package, Field(effective, "--required").Source);
			Assert.Equal(OnboardInputSource.Package, Field(effective, "--optional").Source);
			Assert.Equal(OnboardInputSource.Package, Field(effective, "--substituted").Source);
			Assert.Equal(OnboardInputSource.ExplicitInput, Field(effective, "--answer").Source);

			OnboardPreparationResult result = await coordinator.PrepareAsync(answered, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.Ready, result.Status);
			PreparedOnboardOperation prepared = Assert.IsType<PreparedOnboardOperation>(result.Prepared);
			Journey journey = coordinator.Accept(prepared, CancellationToken.None);
			IReadOnlyDictionary<string, BoardingPassParameterValue?> confirmed = Assert.IsType<BoardingPass>(journey.Pass).Parameters.ReadConfirmedValues(journey.Context);
			foreach (OnboardInputField field in effective.Fields.Where(field => field.Parameter != null))
			{
				Assert.Equal(field.EffectiveValue, Field(result.Description, field.Name).EffectiveValue);
				Assert.Equal(field.EffectiveValue, prepared.Draft.Parameters[field.Name]);
				Assert.Equal(field.EffectiveValue, confirmed[field.Name]);
			}
			Assert.Equal(new[] { "--required=required-default", "--optional=optional-default", "--substituted=resolved-user", "--answer=new-answer" },
				Assert.IsType<BoardingPass>(journey.Pass).Parameters.BuildArguments(journey.Context));
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Theory]
		[InlineData("--name", "InputRequired")]
		[InlineData("--jobs", "Ready")]
		public async Task Explicit_null_after_discovery_is_not_replaced_by_a_declared_default(string argument, string expectedStatus)
		{
			Fixture fixture = new Fixture();
			OnboardFormTestCoordinator coordinator = new OnboardFormTestCoordinator(fixture.Inputs);
			OnboardInputDescription description = await coordinator.DescribeInputsAsync(fixture.Draft(), CancellationToken.None);
			OnboardInputDraft edited = description.Draft with
			{
				Parameters = new Dictionary<string, BoardingPassParameterValue?> { [argument] = null },
			};
			OnboardPreparationResult result = await coordinator.PrepareAsync(edited, CancellationToken.None);
			Assert.Equal(Enum.Parse<OnboardPreparationStatus>(expectedStatus), result.Status);
			Assert.True(result.Description.Draft.Parameters.ContainsKey(argument));
			Assert.Null(result.Description.Draft.Parameters[argument]);
			Assert.Null(Field(result.Description, argument).EffectiveValue);
			Assert.Equal(OnboardInputSource.ExplicitInput, Field(result.Description, argument).Source);
			if (result.Prepared != null)
			{
				Journey journey = coordinator.Accept(result.Prepared, CancellationToken.None);
				BoardingPassParameters parameters = Assert.IsType<BoardingPass>(journey.Pass).Parameters;
				Assert.Null(parameters.ReadConfirmedValues(journey.Context)[argument]);
				Assert.DoesNotContain(parameters.BuildArguments(journey.Context), value => value.StartsWith(argument + "=", StringComparison.Ordinal));
			}
			else
			{
				Assert.Contains(result.Requirements, requirement => requirement.Fields.Contains(argument));
			}
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Theory]
		[InlineData(null)]
		[InlineData("   ")]
		public async Task Explicit_missing_client_preserves_omission_choice_and_returns_fields_without_provisioning(string? client)
		{
			Fixture fixture = new Fixture();
			OnboardInputDraft draft = fixture.Draft() with
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Client] = client, [OnboardInputNames.Root] = fixture.Root },
				Parameters = new Dictionary<string, BoardingPassParameterValue?> { ["--jobs"] = null, ["--name"] = new ParameterText("name") },
				Unattended = true,
			};
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, draft, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.InputRequired, result.Status);
			Assert.Null(result.Prepared);
			Assert.Equal(client, result.Description.Draft.Values[OnboardInputNames.Client]);
			Assert.Null(result.Description.Draft.Parameters["--jobs"]);
			Assert.Contains(result.Requirements, requirement => requirement.Fields.Contains(OnboardInputNames.Client));
			Assert.Equal(0, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Complete_inputs_prepare_without_presentation_and_freeze_before_awaits(bool unattended)
		{
			Fixture fixture = new Fixture();
			Dictionary<string, string?> values = new Dictionary<string, string?>(fixture.Draft().Values);
			Dictionary<string, BoardingPassParameterValue?> parameters = new Dictionary<string, BoardingPassParameterValue?> { ["--name"] = new ParameterText("accepted-name") };
			fixture.Workspaces.Gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task<OnboardPreparationResult> preparing = fixture.Inputs.PrepareAsync(fixture,
				fixture.Draft() with { Values = values, Parameters = parameters, Unattended = unattended }, CancellationToken.None);
			await fixture.Workspaces.Started.Task.WaitAsync(TimeSpan.FromSeconds(5));
			values[OnboardInputNames.Root] = Path.Combine(fixture.Root, "later-edit");
			parameters["--name"] = new ParameterText("later-name");
			fixture.Workspaces.Gate.SetResult();
			OnboardPreparationResult result = await preparing.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(OnboardPreparationStatus.Ready, result.Status);
			PreparedOnboardOperation prepared = Assert.IsType<PreparedOnboardOperation>(result.Prepared);
			Assert.Equal(fixture.Root, prepared.Inputs.Get<string>(DeployLeg.RootKey));
			Assert.Equal(unattended, prepared.Inputs.Get<bool>(DeployLeg.UnattendedKey));
			Assert.Contains("--name=accepted-name", Assert.IsType<BoardingPass>(prepared.Draft.Package).Parameters.BuildArguments(prepared.Inputs));
			Assert.Equal(0, fixture.Tools.Provisions);
			Assert.Equal(1, fixture.RegistryResolves);
		}

		[Theory]
		[InlineData("unknown")]
		[InlineData("wrong-type")]
		[InlineData("disabled-option")]
		public async Task Invalid_package_inputs_are_actionable_and_never_provision(string invalid)
		{
			Fixture fixture = new Fixture();
			Dictionary<string, BoardingPassParameterValue?> parameters = new Dictionary<string, BoardingPassParameterValue?> { ["--name"] = new ParameterText("name") };
			parameters[invalid == "unknown" ? "--unknown" : invalid == "wrong-type" ? "--jobs" : "--flavor"]
				= invalid == "wrong-type" ? new ParameterText("two") : new ParameterNumber(2);
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft() with { Parameters = parameters, Unattended = true }, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
			Assert.NotEmpty(result.Requirements);
			Assert.Null(result.Prepared);
			Assert.Equal(0, fixture.Tools.Checks);
		}

		[Theory]
		[InlineData("unknown-parameter")]
		[InlineData("wrong-type")]
		[InlineData("disabled-option")]
		[InlineData("unknown-input")]
		[InlineData("unknown-input-parameter-name")]
		[InlineData("changed-workspace")]
		public async Task Missing_required_answers_do_not_mask_invalid_inputs(string invalid)
		{
			Fixture fixture = new Fixture();
			Dictionary<string, BoardingPassParameterValue?> parameters = new Dictionary<string, BoardingPassParameterValue?> { ["--name"] = null };
			Dictionary<string, string?> values = new Dictionary<string, string?>(fixture.Draft().Values);
			P4Workspace? selected = null;
			string invalidField;
			switch (invalid)
			{
				case "unknown-input-parameter-name":
					invalidField = "--name";
					values[invalidField] = "value";
					break;
				case "unknown-input":
					invalidField = "unknown-input";
					values[invalidField] = "value";
					break;
				case "changed-workspace":
					invalidField = OnboardInputNames.Workspace;
					selected = new P4Workspace("original-client", fixture.Root, "//Fixture/Main");
					break;
				default:
					invalidField = invalid == "unknown-parameter" ? "--unknown" : invalid == "wrong-type" ? "--jobs" : "--flavor";
					parameters[invalidField] = invalid == "wrong-type" ? new ParameterText("two") : new ParameterNumber(2);
					break;
			}
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft() with
			{
				Parameters = parameters, Values = values, SelectedWorkspace = selected,
			}, CancellationToken.None);

			Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
			Assert.Null(result.Prepared);
			Assert.Contains(result.Requirements, requirement => requirement.Fields.Contains("--name"));
			Assert.Contains(result.Requirements, requirement => requirement.Fields.Contains(invalidField));
			Assert.Equal(0, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Theory]
		[InlineData("number", "")]
		[InlineData("email", " ")]
		public async Task Invalid_required_values_are_validation_failures(string type, string text)
		{
			Fixture fixture = new Fixture();
			BoardingPass pass = Parse("""
				{"version":"v0.02","stream":"//Fixture/Main","parameters":{"--required":{"type":"TYPE","label":"Required","required":true}}}
				""".Replace("TYPE", type, StringComparison.Ordinal));
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft() with
			{
				Package = pass,
				Parameters = new Dictionary<string, BoardingPassParameterValue?> { ["--required"] = new ParameterText(text) },
			}, CancellationToken.None);

			Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
			Assert.Null(result.Prepared);
			Assert.Contains(result.Requirements, requirement => requirement.Fields.Contains("--required"));
			Assert.Equal(0, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Fact]
		public async Task Requested_missing_workspace_remains_an_input_requirement()
		{
			Fixture fixture = new Fixture();
			Dictionary<string, string?> values = new Dictionary<string, string?>(fixture.Draft().Values) { [OnboardInputNames.Workspace] = "missing" };
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft() with { Values = values }, CancellationToken.None);
			Assert.Null(result.Prepared);
			Assert.Contains(result.Requirements, requirement => requirement.Fields.Contains(OnboardInputNames.Workspace));
			Assert.Equal(0, fixture.Tools.Checks);
		}

		[Fact]
		public async Task Workspace_selection_replaces_discovered_defaults_and_requires_exact_review()
		{
			Fixture fixture = new Fixture();
			P4Workspace workspace = new P4Workspace("existing", fixture.Root, "//Fixture/Previous", "ssl:selected:1666", "selected-user");
			fixture.Workspaces.Workspaces = new[] { workspace };
			fixture.Workspaces.Check = new P4WorkspaceValidation(null, workspace);
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(new OnboardInputDraft(Parse()), CancellationToken.None);
			Dictionary<string, string?> values = new Dictionary<string, string?>(description.Draft.Values) { [OnboardInputNames.Workspace] = workspace.Name };
			OnboardPreparationResult review = await fixture.Inputs.PrepareAsync(fixture, description.Draft with { Values = values }, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ReviewRequired, review.Status);
			Assert.Equal(workspace.Name, review.Description.Draft.Values[OnboardInputNames.Client]);
			Assert.Equal(workspace.Root, review.Description.Draft.Values[OnboardInputNames.Root]);
			Assert.Equal(workspace.Port, review.Description.Draft.Values[OnboardInputNames.Port]);
			OnboardPreparationResult ready = await fixture.Inputs.PrepareAsync(fixture,
				review.Description.Draft with { WorkspaceReview = review.WorkspaceReview }, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.Ready, ready.Status);
			fixture.Workspaces.Check = fixture.Workspaces.Check with { Workspace = workspace with { Stream = "//Fixture/Changed" } };
			OnboardPreparationResult changed = await fixture.Inputs.PrepareAsync(fixture, ready.Prepared!.Draft, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ReviewRequired, changed.Status);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Changed_workspace_selection_after_discovery_requires_fresh_review_before_accepting_the_new_workspace(bool scalarSelector)
		{
			Fixture fixture = new Fixture();
			P4Workspace first = new P4Workspace("first", Path.Combine(fixture.Root, "first"), "//Fixture/Previous", "ssl:first:1666", "first-user");
			P4Workspace second = new P4Workspace("second", Path.Combine(fixture.Root, "second"), "//Fixture/Other", "ssl:second:1666", "second-user");
			fixture.Workspaces.Workspaces = new[] { first, second };
			fixture.Workspaces.Check = new P4WorkspaceValidation(null, first);
			OnboardFormTestCoordinator coordinator = new OnboardFormTestCoordinator(fixture.Inputs);
			OnboardInputDescription description = await coordinator.DescribeInputsAsync(new OnboardInputDraft(Parse())
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Workspace] = first.Name },
			}, CancellationToken.None);
			OnboardPreparationResult firstReview = await coordinator.PrepareAsync(description.Draft, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ReviewRequired, firstReview.Status);
			OnboardPreparationResult firstReady = await coordinator.PrepareAsync(firstReview.Description.Draft with { WorkspaceReview = firstReview.WorkspaceReview }, CancellationToken.None);
			PreparedOnboardOperation retained = Assert.IsType<PreparedOnboardOperation>(firstReady.Prepared);
			Dictionary<string, string?> values = new Dictionary<string, string?>(retained.Draft.Values);
			if (scalarSelector)
			{
				values[OnboardInputNames.Workspace] = second.Name;
			}
			else
			{
				values.Remove(OnboardInputNames.Workspace);
			}
			fixture.Workspaces.Check = new P4WorkspaceValidation(null, second);
			OnboardPreparationResult changed = await coordinator.PrepareAsync(retained.Draft with
			{
				Values = values,
				SelectedWorkspace = scalarSelector ? retained.Draft.SelectedWorkspace : second,
			}, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ReviewRequired, changed.Status);
			Assert.Null(changed.Prepared);
			Assert.Null(changed.Description.Draft.WorkspaceReview);
			Assert.Equal(second, changed.Description.Draft.SelectedWorkspace);
			Assert.Equal(second.Name, changed.Description.Draft.Values[OnboardInputNames.Workspace]);
			Assert.Equal(second.Name, changed.Description.Draft.Values[OnboardInputNames.Client]);
			Assert.Equal(second.Root, changed.Description.Draft.Values[OnboardInputNames.Root]);
			Assert.Equal(second.Port, changed.Description.Draft.Values[OnboardInputNames.Port]);
			Assert.Equal(second.User, changed.Description.Draft.Values[OnboardInputNames.User]);
			Assert.Equal(second, changed.WorkspaceReview?.Check.Workspace);
			Assert.Equal(1, fixture.Tools.Checks);
			Assert.Empty(coordinator.Enqueued);

			OnboardPreparationResult ready = await coordinator.PrepareAsync(changed.Description.Draft with { WorkspaceReview = changed.WorkspaceReview }, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.Ready, ready.Status);
			Journey accepted = coordinator.Accept(Assert.IsType<PreparedOnboardOperation>(ready.Prepared), CancellationToken.None);
			Assert.Equal(second.Name, accepted.Context.Get<string>(DeployLeg.ClientKey));
			Assert.Equal(second.Root, accepted.Context.Get<string>(DeployLeg.RootKey));
			Assert.Equal(second.Port, accepted.Context.Get<string>(DeployLeg.PortKey));
			Assert.Equal(second.User, accepted.Context.Get<string>(DeployLeg.UserKey));
			Assert.Equal(2, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Fact]
		public async Task Clearing_a_retained_workspace_selector_clears_inherited_inputs_and_the_previous_review()
		{
			Fixture fixture = new Fixture();
			P4Workspace workspace = new P4Workspace("existing", fixture.Root, "//Fixture/Previous", "ssl:selected:1666", "selected-user");
			fixture.Workspaces.Workspaces = new[] { workspace };
			fixture.Workspaces.Check = new P4WorkspaceValidation(null, workspace);
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(new OnboardInputDraft(Parse())
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Workspace] = workspace.Name },
			}, CancellationToken.None);
			OnboardPreparationResult review = await fixture.Inputs.PrepareAsync(fixture, description.Draft, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ReviewRequired, review.Status);
			OnboardInputDraft retained = review.Description.Draft with { WorkspaceReview = review.WorkspaceReview };
			Dictionary<string, string?> values = new Dictionary<string, string?>(retained.Values) { [OnboardInputNames.Workspace] = null };
			OnboardPreparationResult cleared = await fixture.Inputs.PrepareAsync(fixture, retained with { Values = values }, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.InputRequired, cleared.Status);
			Assert.Null(cleared.Prepared);
			Assert.Null(cleared.Description.Draft.SelectedWorkspace);
			Assert.Null(cleared.Description.Draft.WorkspaceReview);
			Assert.True(cleared.Description.Draft.Values.ContainsKey(OnboardInputNames.Workspace));
			Assert.Null(cleared.Description.Draft.Values[OnboardInputNames.Workspace]);
			Assert.Null(cleared.Description.Draft.Values[OnboardInputNames.Client]);
			Assert.Null(cleared.Description.Draft.Values[OnboardInputNames.Root]);
			Assert.Contains(cleared.Requirements, requirement => requirement.Fields.Contains(OnboardInputNames.Client));
			Assert.Contains(cleared.Requirements, requirement => requirement.Fields.Contains(OnboardInputNames.Root));
			Assert.Equal(0, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Theory]
		[InlineData(false, OnboardInputNames.Port, false)]
		[InlineData(false, OnboardInputNames.User, false)]
		[InlineData(true, OnboardInputNames.Port, false)]
		[InlineData(true, OnboardInputNames.User, false)]
		[InlineData(false, OnboardInputNames.Port, true)]
		[InlineData(false, OnboardInputNames.User, true)]
		[InlineData(true, OnboardInputNames.Port, true)]
		[InlineData(true, OnboardInputNames.User, true)]
		public async Task Selected_workspace_cannot_override_or_accept_inconsistent_explicit_connection(bool retry, string field, bool explicitNull)
		{
			Fixture fixture = new Fixture();
			P4Workspace selected = new P4Workspace("fixture-client", fixture.Root, "//Fixture/Main", "ssl:selected:1666", "selected-user");
			Dictionary<string, string?> values = new Dictionary<string, string?>(fixture.Draft().Values)
			{
				[OnboardInputNames.Port] = selected.Port,
				[OnboardInputNames.User] = selected.User,
			};
			values[field] = explicitNull ? null : field == OnboardInputNames.Port ? "ssl:other:1666" : "other-user";
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(fixture.Draft() with
			{
				Values = values, SelectedWorkspace = selected, IsRetry = retry,
			}, CancellationToken.None);
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, description.Draft, CancellationToken.None);

			Assert.NotEqual(OnboardPreparationStatus.Ready, result.Status);
			Assert.Null(result.Prepared);
			Assert.Same(selected, result.Description.Draft.SelectedWorkspace);
			Assert.Equal(values[field], result.Description.Draft.Values[field]);
			Assert.Equal(retry ? OnboardInputSource.RetryHistory : OnboardInputSource.ExplicitInput, Field(result.Description, field).Source);
			if (!explicitNull)
			{
				Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
				Assert.Contains(result.Requirements, requirement => requirement.Fields.Contains(OnboardInputNames.Workspace));
			}
			Assert.False(fixture.Workspaces.Started.Task.IsCompleted);
			Assert.Equal(0, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Fact]
		public async Task An_explicit_workspace_object_without_a_scalar_selector_is_preserved_and_reviewed()
		{
			Fixture fixture = new Fixture();
			P4Workspace workspace = new P4Workspace("object-selection", fixture.Root, "//Fixture/Previous", "ssl:selected:1666", "selected-user");
			fixture.Workspaces.Check = new P4WorkspaceValidation(null, workspace);
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(new OnboardInputDraft(Parse()) { SelectedWorkspace = workspace }, CancellationToken.None);
			Assert.Same(workspace, description.Draft.SelectedWorkspace);
			Assert.Equal(workspace.Name, description.Draft.Values[OnboardInputNames.Workspace]);
			Assert.Equal(workspace.Name, description.Draft.Values[OnboardInputNames.Client]);
			Assert.Equal(workspace.Root, description.Draft.Values[OnboardInputNames.Root]);
			Assert.Equal(workspace.Port, description.Draft.Values[OnboardInputNames.Port]);
			Assert.Equal(workspace.User, description.Draft.Values[OnboardInputNames.User]);
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, description.Draft, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ReviewRequired, result.Status);
			Assert.Equal(workspace, result.WorkspaceReview?.Check.Workspace);
			Assert.Null(result.Prepared);
			Assert.Equal(0, fixture.Tools.Checks);
		}

		[Theory]
		[InlineData("AuthenticationRequired", "AuthenticationRequired", "Authentication")]
		[InlineData("AuthorizationDenied", "ValidationFailed", "Authorization")]
		[InlineData("Unavailable", "ValidationFailed", "Prerequisite")]
		public async Task Horde_status_evidence_remains_distinct(string failureKind, string expectedStatus, string expectedKind)
		{
			Fixture fixture = new Fixture();
			fixture.Tools.Failure = new HordeToolException(Enum.Parse<HordeToolFailureKind>(failureKind), "fixture provider failure");
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft(), CancellationToken.None);
			Assert.Equal(Enum.Parse<OnboardPreparationStatus>(expectedStatus), result.Status);
			Assert.Equal(Enum.Parse<OnboardRequirementKind>(expectedKind), Assert.Single(result.Requirements).Kind);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Fact]
		public async Task Perforce_connectivity_failure_does_not_claim_expired_authentication()
		{
			Fixture fixture = new Fixture();
			fixture.Workspaces.Failure = new IOException("connection unavailable");
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft(), CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
			Assert.Equal(OnboardRequirementKind.Prerequisite, Assert.Single(result.Requirements).Kind);
			Assert.Equal("Perforce", Assert.Single(result.Requirements).Service);
		}

		[Fact]
		public async Task Retry_retains_saved_package_and_known_inputs_while_excluding_output_and_secrets()
		{
			Fixture fixture = new Fixture();
			BoardingPass pass = Parse();
			FlightPlanContext context = new FlightPlanContext();
			context.Set(DeployLeg.ClientKey, "saved-client");
			context.Set(DeployLeg.RootKey, fixture.Root);
			context.Set(DeployLeg.ToolIdKey, "saved-tool");
			pass.Parameters.Confirm(context, new Dictionary<string, BoardingPassParameterValue?> { ["--name"] = new ParameterText("saved"), ["--jobs"] = null });
			context.Set("execution.result", "runtime output");
			context.SetEphemeral("credential", "private");
			Journey journey = new Journey("previous", "previous", pass, context, Array.Empty<ResolvedLeg>());
			journey.TryTransition(JourneyState.Running);
			journey.TryTransition(JourneyState.Cancelled);
			OnboardInputDraft retry = OnboardInputPreparation.CreateRetryDraft(journey);
			Assert.Same(pass, retry.Package);
			Assert.Null(retry.Parameters["--jobs"]);
			Assert.Equal("saved-tool", retry.Values[OnboardInputNames.ToolId]);
			Assert.False(retry.Values.ContainsKey("execution.result"));
			Assert.False(retry.Values.ContainsKey("credential"));
			Assert.Empty(retry.LegInputs.Snapshot());
			OnboardPreparationResult prepared = await fixture.Inputs.PrepareAsync(fixture, retry, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.Ready, prepared.Status);
			Assert.Null(prepared.Prepared!.Inputs.Get<string>("execution.result"));
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Failed_workspace_choices_only_block_an_explicit_workspace_selection(bool selectingWorkspace)
		{
			Fixture fixture = new Fixture();
			fixture.Workspaces.ListFailure = new IOException("Workspace choices unavailable.");
			OnboardInputDraft draft = fixture.Draft() with
			{
				Values = selectingWorkspace
					? new Dictionary<string, string?> { [OnboardInputNames.Workspace] = "existing" }
					: new Dictionary<string, string?> { [OnboardInputNames.Client] = "new-workspace" },
			};

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, draft, CancellationToken.None);

			Assert.Equal(1, fixture.Workspaces.Lists);
			Assert.Equal(selectingWorkspace ? OnboardPreparationStatus.ValidationFailed : OnboardPreparationStatus.Ready, result.Status);
			Assert.Equal(selectingWorkspace ? 0 : 1, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
			if (selectingWorkspace)
			{
				Assert.Null(result.Prepared);
				Assert.Contains(result.Requirements, requirement => requirement.Service == "Perforce" && requirement.Kind == OnboardRequirementKind.Prerequisite);
			}
			else
			{
				Assert.NotNull(result.Prepared);
				Assert.Empty(result.Requirements);
				Assert.Equal(OnboardInputSource.WorkspaceSuggestion, Field(result.Description, OnboardInputNames.Root).Source);
			}
		}

		[Theory]
		[InlineData(StringComparison.OrdinalIgnoreCase, true)]
		[InlineData(StringComparison.Ordinal, false)]
		public async Task Workspace_selection_casing_preserves_review_only_when_the_server_matches_it(StringComparison comparison, bool matches)
		{
			Fixture fixture = new Fixture();
			P4Workspace workspace = new P4Workspace("Existing", fixture.Root, "//Fixture/Main", "ssl:fixture:1666", "fixture-user");
			fixture.Workspaces.Workspaces = new[] { workspace };
			fixture.Workspaces.NameComparison = comparison;
			fixture.Workspaces.Check = new P4WorkspaceValidation(null, workspace, StreamComparison: comparison);
			OnboardPreparationResult review = await fixture.Inputs.PrepareAsync(fixture, new OnboardInputDraft(Parse())
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Workspace] = workspace.Name },
			}, CancellationToken.None);
			Assert.Equal(OnboardPreparationStatus.ReviewRequired, review.Status);
			OnboardInputDraft retained = review.Description.Draft with
			{
				WorkspaceReview = review.WorkspaceReview,
				Values = new Dictionary<string, string?>(review.Description.Draft.Values) { [OnboardInputNames.Workspace] = "EXISTING" },
			};

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, retained, CancellationToken.None);

			Assert.Equal(matches ? OnboardPreparationStatus.Ready : OnboardPreparationStatus.ValidationFailed, result.Status);
			Assert.Equal(matches ? 1 : 0, fixture.Tools.Checks);
			if (matches)
			{
				Assert.Equal(review.WorkspaceReview, result.Prepared?.Draft.WorkspaceReview);
				Assert.Empty(result.Requirements);
			}
			else
			{
				Assert.Null(result.Description.Draft.SelectedWorkspace);
				Assert.Null(result.Description.Draft.WorkspaceReview);
			}
		}

		[Fact]
		public async Task Complete_explicit_fields_do_not_wait_for_optional_workspace_listing()
		{
			Fixture fixture = new Fixture();
			fixture.Workspaces.ListGate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft(), CancellationToken.None)
				.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Equal(OnboardPreparationStatus.Ready, result.Status);
			Assert.Equal(0, fixture.Workspaces.Lists);
		}

		[Fact]
		public void Retry_without_known_input_reconstruction_has_a_typed_result()
		{
			TravelPackage package = new UnsupportedPass();
			Journey previous = new Journey("previous", "previous", package, new FlightPlanContext(), Array.Empty<ResolvedLeg>());
			previous.TryTransition(JourneyState.Running);
			previous.TryTransition(JourneyState.Failed);
			LegRetryNotSupportedException unavailable = Assert.Throws<LegRetryNotSupportedException>(() => OnboardInputPreparation.CreateRetryDraft(previous));
			Assert.Equal("unknown-inputs", unavailable.Type);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task A_failed_requested_workspace_listing_returns_a_prerequisite_without_claiming_the_workspace_is_missing(bool lowerCaseName)
		{
			Fixture fixture = new Fixture();
			fixture.Workspaces.ListFailure = new IOException("Workspace listing failed");
			Dictionary<string, string?> values = new Dictionary<string, string?>(fixture.Draft().Values)
			{
				[OnboardInputNames.Workspace] = lowerCaseName ? "workspace" : "Workspace",
			};

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft() with { Values = values }, CancellationToken.None);

			Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
			OnboardRequirement requirement = Assert.Single(result.Requirements);
			Assert.Equal(OnboardRequirementKind.Prerequisite, requirement.Kind);
			Assert.Equal("Perforce", requirement.Service);
			Assert.DoesNotContain("unavailable", requirement.Message, StringComparison.OrdinalIgnoreCase);
			Assert.Null(result.Prepared);
			Assert.Equal(0, fixture.Tools.Checks);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Workspace_discovery_internal_cancellation_returns_a_Perforce_prerequisite(bool preparing)
		{
			Fixture fixture = new Fixture();
			fixture.Workspaces.ListFailure = new OperationCanceledException("Provider timeout");
			OnboardInputDraft draft = fixture.Draft() with
			{
				Values = new Dictionary<string, string?>(fixture.Draft().Values) { [OnboardInputNames.Workspace] = "Workspace" },
			};
			OnboardInputDescription description;
			if (preparing)
			{
				OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, draft, CancellationToken.None);
				Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
				Assert.Null(result.Prepared);
				description = result.Description;
			}
			else
			{
				description = await fixture.Inputs.DescribeAsync(draft, CancellationToken.None);
			}
			OnboardRequirement requirement = Assert.Single(description.Requirements);
			Assert.Equal(OnboardRequirementKind.Prerequisite, requirement.Kind);
			Assert.Equal("Perforce", requirement.Service);
			Assert.Equal(0, fixture.Tools.Checks);
		}

		[Fact]
		public async Task Workspace_validation_internal_cancellation_returns_a_Perforce_prerequisite()
		{
			Fixture fixture = new Fixture();
			fixture.Workspaces.Failure = new OperationCanceledException("Provider timeout");

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft(), CancellationToken.None);

			Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
			Assert.Null(result.Prepared);
			OnboardRequirement requirement = Assert.Single(result.Requirements);
			Assert.Equal(OnboardRequirementKind.Prerequisite, requirement.Kind);
			Assert.Equal("Perforce", requirement.Service);
			Assert.Equal(0, fixture.Tools.Checks);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Unexpected_tool_availability_failures_return_a_Horde_prerequisite(bool internalCancellation)
		{
			Fixture fixture = new Fixture();
			fixture.Tools.Failure = internalCancellation
				? new OperationCanceledException("Provider timeout") : new ObjectDisposedException("Tool service");

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, fixture.Draft(), CancellationToken.None);

			Assert.Equal(OnboardPreparationStatus.ValidationFailed, result.Status);
			Assert.Null(result.Prepared);
			OnboardRequirement requirement = Assert.Single(result.Requirements);
			Assert.Equal(OnboardRequirementKind.Prerequisite, requirement.Kind);
			Assert.Equal("Horde", requirement.Service);
			Assert.Equal(1, fixture.Tools.Checks);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Fact]
		public async Task Caller_cancellation_during_tool_availability_is_preserved()
		{
			Fixture fixture = new Fixture();
			using CancellationTokenSource caller = new CancellationTokenSource();
			fixture.Tools.Check = () =>
			{
				caller.Cancel();
				return Task.FromException(new OperationCanceledException(caller.Token));
			};

			OperationCanceledException exception = await Assert.ThrowsAnyAsync<OperationCanceledException>(() =>
				fixture.Inputs.PrepareAsync(fixture, fixture.Draft(), caller.Token));

			Assert.Equal(caller.Token, exception.CancellationToken);
			Assert.Equal(0, fixture.Tools.Provisions);
		}

		[Theory]
		[InlineData("WORKSPACE")]
		[InlineData("workspace")]
		public async Task Workspace_names_use_the_providers_case_handling(string requestedName)
		{
			Fixture fixture = new Fixture();
			fixture.Workspaces.NameComparison = StringComparison.OrdinalIgnoreCase;
			P4Workspace workspace = new P4Workspace("Workspace", fixture.Root, "//Fixture/Main", "ssl:fixture:1666", "fixture-user");
			fixture.Workspaces.Workspaces = new[] { workspace };
			OnboardInputDraft draft = fixture.Draft() with
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Workspace] = requestedName },
			};

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, draft, CancellationToken.None);

			Assert.Equal(OnboardPreparationStatus.Ready, result.Status);
			Assert.Equal(workspace.Name, result.Description.Draft.SelectedWorkspace?.Name);
			Assert.Equal(workspace.Name, Assert.IsType<PreparedOnboardOperation>(result.Prepared).Inputs.Get<string>(DeployLeg.ClientKey));
		}

		[Theory]
		[InlineData(StringComparison.OrdinalIgnoreCase, "WORKSPACE", true)]
		[InlineData(StringComparison.Ordinal, "WORKSPACE", false)]
		[InlineData(StringComparison.Ordinal, "Workspace", true)]
		public async Task Explicit_client_casing_uses_the_discovered_server_rule_after_workspace_choices_are_removed(StringComparison comparison, string client, bool matches)
		{
			Fixture fixture = new Fixture();
			fixture.Workspaces.NameComparison = comparison;
			P4Workspace workspace = new P4Workspace("Workspace", fixture.Root, "//Fixture/Main", "ssl:fixture:1666", "fixture-user");
			fixture.Workspaces.Workspaces = new[] { workspace };
			OnboardInputDraft draft = fixture.Draft() with
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Workspace] = workspace.Name, [OnboardInputNames.Client] = client },
			};
			OnboardInputDescription description = await fixture.Inputs.DescribeAsync(draft, CancellationToken.None);
			Assert.Equal(!matches, Field(description, OnboardInputNames.Workspace).Error != null);
			Dictionary<string, string?> values = new Dictionary<string, string?>(description.Draft.Values);
			values.Remove(OnboardInputNames.Workspace);

			OnboardPreparationResult result = await fixture.Inputs.PrepareAsync(fixture, description.Draft with { Values = values }, CancellationToken.None);

			Assert.Equal(matches ? OnboardPreparationStatus.Ready : OnboardPreparationStatus.ValidationFailed, result.Status);
			Assert.Equal(1, fixture.Workspaces.Lists);
			Assert.Equal(client, result.Description.Draft.Values[OnboardInputNames.Client]);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void Drive_enumeration_failure_returns_no_suggestions(bool accessDenied)
		{
			IReadOnlyList<OnboardDrive> drives = OnboardInputPreparation.EnumerateDrives(() =>
				throw (accessDenied ? new UnauthorizedAccessException("Drive access denied") : new IOException("Drive enumeration failed")));

			Assert.Empty(drives);
		}

		sealed record UnsupportedPass() : TravelPackage("unsupported", "{}")
		{
			public override IReadOnlyList<Facet> Facets => Array.Empty<Facet>();
			public override IReadOnlyList<DeclaredLeg> Legs => new[] { new DeclaredLeg("unknown-inputs", "unknown-inputs", Array.Empty<string>(), null) };
		}

		static BoardingPass Parse(string ticket = Ticket) => Assert.IsType<BoardingPass>(new BoardingPassParser().TryParsePackage("fixture", ticket));
		static OnboardInputField Field(OnboardInputDescription description, string name) => description.Fields.Single(field => field.Name == name);

		sealed class Fixture
		{
			public string Root { get; } = Path.Combine(Path.GetTempPath(), $"onboard-input-{Guid.NewGuid():N}");
			public JsonConfig<UnrealOnboardSettings> Settings { get; }
			public WorkspacesBoundary Workspaces { get; } = new WorkspacesBoundary();
			public ToolsBoundary Tools { get; } = new ToolsBoundary();
			public OnboardInputPreparation Inputs { get; }
			public int RegistryResolves { get; private set; }
			public Fixture(IReadOnlyList<OnboardDrive>? drives = null, IPerforceEnvironment? environment = null)
			{
				Settings = new JsonConfig<UnrealOnboardSettings>(new FileReference(Path.Combine(Root, "unused-settings.json")));
				DeployLeg executor = new DeployLeg(Workspaces, Tools, new UnusedRunner(), new UnattendedDeployResources());
				Inputs = new OnboardInputPreparation(() => { RegistryResolves++; return LegRegistry.Build(new[] { executor }); },
					Workspaces, Settings, environment ?? new EnvironmentBoundary(), Tools, NullLogger<OnboardInputPreparation>.Instance,
					() => drives ?? new[] { new OnboardDrive(Path.GetPathRoot(Root)!, 1000) });
			}
			public OnboardInputDraft Draft() => new OnboardInputDraft(Parse())
			{
				Values = new Dictionary<string, string?> { [OnboardInputNames.Client] = "fixture-client", [OnboardInputNames.Root] = Root },
				Parameters = new Dictionary<string, BoardingPassParameterValue?> { ["--name"] = new ParameterText("name") },
			};
		}

		sealed class EnvironmentBoundary : IPerforceEnvironment
		{
			readonly string? _client;
			public EnvironmentBoundary(string? client = null) => _client = client;
			public string? GetValue(string name) => name switch { "P4PORT" => "ssl:fixture:1666", "P4USER" => "fixture-user", "P4CLIENT" => _client, _ => null };
			public IReadOnlyDictionary<string, string> GetAllVariables() => ReadOnlyDictionary<string, string>.Empty;
		}

		sealed class WorkspacesBoundary : IP4WorkspaceProvider
		{
			public IReadOnlyList<P4Workspace> Workspaces { get; set; } = Array.Empty<P4Workspace>();
			public StringComparison NameComparison { get; set; } = StringComparison.Ordinal;
			public P4WorkspaceValidation Check { get; set; } = new P4WorkspaceValidation(null);
			public Exception? Failure { get; set; }
			public TaskCompletionSource? Gate { get; set; }
			public TaskCompletionSource Started { get; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public TaskCompletionSource? ListGate { get; set; }
			public Exception? ListFailure { get; set; }
			public int Lists { get; private set; }
			public async Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
			{
				Lists++;
				if (ListGate != null)
				{
					await ListGate.Task.WaitAsync(ct);
				}
				if (ListFailure != null)
				{
					throw ListFailure;
				}
				return new P4WorkspaceList(Workspaces, port, user, NameComparison);
			}
			public async Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
			{
				Started.TrySetResult();
				if (Gate != null)
				{
					await Gate.Task.WaitAsync(ct);
				}
				if (Failure != null)
				{
					throw Failure;
				}
				return Check;
			}
		}

		sealed class ToolsBoundary : IHordeToolService
		{
			public int Checks { get; private set; }
			public int Provisions { get; private set; }
			public Exception? Failure { get; set; }
			public Func<Task>? Check { get; set; }
			public Task CheckAvailabilityAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
			{
				Checks++;
				return Check?.Invoke() ?? (Failure == null ? Task.CompletedTask : Task.FromException(Failure));
			}
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
			{
				Provisions++;
				throw new NotSupportedException();
			}
			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();
			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}

		sealed class UnusedRunner : IProcessRunner
		{
			public void Start(ILaunchBlock launch) => throw new NotSupportedException();
			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch) => throw new NotSupportedException();
		}
	}
}
