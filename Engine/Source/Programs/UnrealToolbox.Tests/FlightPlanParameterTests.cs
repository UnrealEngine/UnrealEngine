// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Collections.ObjectModel;
using System.Collections.Concurrent;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless.XUnit;
using Avalonia.Threading;
using Avalonia.VisualTree;
using CommunityToolkit.Mvvm.Input;
using EpicGames.Core;
using EpicGames.Perforce;
using FluentAvalonia.Styling;
using FluentAvalonia.UI.Controls;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class FlightPlanParameterTests : IDisposable
	{
		[Theory]
		[InlineData("Failed", false)]
		[InlineData("Cancelled", false)]
		[InlineData("Failed", true)]
		[InlineData("Cancelled", true)]
		public async Task Retry_restores_reviewed_inputs_and_preserves_the_previous_attempt(string outcomeName, bool history)
		{
			JourneyState outcome = Enum.Parse<JourneyState>(outcomeName);
			using FlightPlanViewModel originalPlan = MakePlan(out RecordingCoordinator originalCoordinator, out DeployLeg originalLeg, out _);
			originalLeg.ToolId = "saved-tool";
			originalLeg.PinnedDeploymentId = "saved-deployment";
			Input(originalPlan, "--label").Text = "Saved choice";
			Input(originalPlan, "--symbols").IsChecked = false;
			Input(originalPlan, "--jobs").Text = "";
			await originalPlan.ConfirmAsync();
			Journey original = Assert.Single(originalCoordinator.Enqueued);
			original.Context.SetEphemeral("session.credential", "synthetic-private-value");
			original.Context.Set("execution.result", "previous-runtime-output");
			Assert.True(original.TryTransition(JourneyState.Running));
			Assert.True(original.TryTransition(outcome));
			if (history)
			{
				JourneyRecord record = new JourneyRecord
				{
					Id = original.Id, DisplayName = original.DisplayName, PackageIdentifier = original.Pass.Identifier,
					CreatedAt = DateTimeOffset.UtcNow, Status = outcome, FlightPlan = original.Context.Snapshot()
				};
				JourneyRecord restored = JsonSerializer.Deserialize<JourneyRecord>(JsonSerializer.Serialize(record, UnrealOnboardJson.Options), UnrealOnboardJson.Options)!;
				original = Journey.FromRecord(restored, Parse(Ticket), Array.Empty<ResolvedLeg>(), Array.Empty<OutputLine>());
			}
			using FlightPlanViewModel defaults = MakePlan(out RecordingCoordinator retryCoordinator, out DeployLeg retryLeg, out RecordingRunner runner);
			defaults.Dispose();
			using FlightPlanViewModel retry = new FlightPlanViewModel(retryCoordinator, original.DisplayName, original.Pass, defaults.Legs,
				retryInputs: new FlightPlanContext(original.Context.Snapshot()));
			Assert.Equal("Saved choice", Input(retry, "--label").Text);
			Assert.False(Input(retry, "--symbols").IsChecked);
			Assert.Null(Input(retry, "--jobs").Value);
			Assert.Equal(originalLeg.Root, retryLeg.Root);
			Assert.Equal(originalLeg.Client, retryLeg.Client);
			Assert.Equal(originalLeg.User, retryLeg.User);
			Assert.Equal(originalLeg.Port, retryLeg.Port);
			Assert.Equal("saved-tool", retryLeg.ToolId);
			Assert.Equal("saved-deployment", retryLeg.PinnedDeploymentId);
			Assert.Empty(retryCoordinator.Enqueued);
			await retry.ConfirmAsync();
			await retry.ConfirmAsync();
			Journey attempt = Assert.Single(retryCoordinator.Enqueued);
			Assert.NotEqual(original.Id, attempt.Id);
			Assert.Null(attempt.Context.Get<string>("session.credential"));
			Assert.Null(attempt.Context.Get<string>("execution.result"));
			Assert.True(retry.IsRetry);
			Assert.DoesNotContain("current tool defaults", retry.RetryGuidance);
			Assert.Equal(outcome, original.State);
			Assert.Equal(Ticket, attempt.Pass.RawJson);
			await retryLeg.ExecuteAsync(null, _directory, attempt.Pass, attempt.Context, new DiscardOutput(), CancellationToken.None);
			ContainedLaunch launch = Assert.IsType<ContainedLaunch>(runner.Launch);
			Assert.Contains("--label=Saved choice", launch.Arguments);
			Assert.Contains("--symbols=false", launch.Arguments);
			Assert.DoesNotContain(launch.Arguments, argument => argument.StartsWith("--jobs=", StringComparison.Ordinal));
		}

		[Fact]
		public async Task Retry_revalidates_the_saved_workspace_before_enqueuing()
		{
			using FlightPlanViewModel original = MakePlan(out RecordingCoordinator originalCoordinator, out _, out _);
			await original.ConfirmAsync();
			Journey previous = Assert.Single(originalCoordinator.Enqueued);
			using FlightPlanViewModel defaults = MakePlan(out RecordingCoordinator coordinator, out _, out _, workspaces: new CheckedWorkspaces { Unavailable = true });
			defaults.Dispose();
			using FlightPlanViewModel retry = new FlightPlanViewModel(coordinator, "retry", previous.Pass, defaults.Legs,
				retryInputs: new FlightPlanContext(previous.Context.Snapshot()));
			await retry.CheckInputsAsync();
			Assert.False(retry.CanLaunch);
			await retry.ConfirmAsync();
			Assert.Empty(coordinator.Enqueued);
		}
		[Fact]
		public void Older_retry_records_disclose_current_tool_defaults()
		{
			using FlightPlanViewModel defaults = MakePlan(out RecordingCoordinator coordinator, out _, out _);
			defaults.Dispose();
			using FlightPlanViewModel retry = new FlightPlanViewModel(coordinator, "older", defaults.Package, defaults.Legs,
				retryInputs: new FlightPlanContext());
			Assert.True(retry.IsRetry);
			Assert.Contains("current tool defaults", retry.RetryGuidance);
			Assert.False(retry.CanConfirm);
		}
		const string Ticket = """
			{
			  "version":"v0.02", "description":"Parameter form fixture", "stream":"//Fixture/Main",
			  "parameters": {
			    "--flavor":{"type":"combobox","label":"Flavor","default":1,"options":[
			      {"label":"Standard","value":1},{"divider":true},
			      {"label":"Preview","value":2},{"label":"Unavailable","value":3,"disabled":true}]},
			    "--symbols":{"type":"checkbox","label":"Debug symbols","default":true},
			    "--label":{"type":"string","label":"Build label","description":"A label for this workspace.","required":true,"default":"Default label"},
			    "--jobs":{"type":"number","label":"Workers","default":1.5},
			    "--email":{"type":"email","label":"Notification email","default":"builder@example.test"}
			  }
			}
			""";

		readonly DirectoryReference _directory = new DirectoryReference(Path.Combine(Path.GetTempPath(), $"uc-parameter-form-{Guid.NewGuid():N}"));

		public FlightPlanParameterTests() => DirectoryReference.CreateDirectory(_directory);

		[Fact]
		public void The_form_uses_all_five_shared_definitions_and_defaults()
		{
			using FlightPlanViewModel plan = MakePlan(out _, out _, out _);
			Assert.Equal(5, plan.Parameters.Count);
			Assert.Equal(5, plan.Parameters.Select(input => input.Definition.Type).Distinct().Count());
			Assert.Equal(new ParameterNumber(1), Input(plan, "--flavor").Value);
			Assert.True(Input(plan, "--symbols").IsChecked);
			Assert.Equal("Default label", Input(plan, "--label").Text);
			Assert.Equal("Build label *", Input(plan, "--label").Caption);
			Assert.Equal("A label for this workspace.", Input(plan, "--label").Definition.Description);
			Assert.Equal(new ParameterNumber(1.5), Input(plan, "--jobs").Value);
			Assert.Equal("builder@example.test", Input(plan, "--email").Text);
			Assert.True(plan.CanConfirm);
		}

		[Fact]
		public async Task Launch_freezes_reviewed_inputs_and_the_real_deploy_leg_receives_them()
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out RecordingRunner runner);
			BoardingPassParameterViewModel flavor = Input(plan, "--flavor");
			flavor.SelectedChoice = flavor.Choices.Single(choice => choice.Value == new ParameterNumber(2));
			Input(plan, "--symbols").IsChecked = false;
			Input(plan, "--label").Text = "Reviewed \"label\" & | $()";
			Input(plan, "--jobs").Text = 2.5.ToString(CultureInfo.CurrentCulture);
			Input(plan, "--email").Text = "reviewed@example.test";
			Assert.True(plan.CanConfirm);

			await plan.ConfirmAsync();
			Journey journey = Assert.Single(coordinator.Enqueued);
			Input(plan, "--label").Text = "Later edit";
			await plan.ConfirmAsync();
			Assert.Single(coordinator.Enqueued);
			Assert.False(plan.CanConfirm);

			await leg.ExecuteAsync(null, _directory, journey.Pass, journey.Context, new DiscardOutput(), CancellationToken.None);
			ContainedLaunch launch = Assert.IsType<ContainedLaunch>(runner.Launch);
			Assert.Contains("--root=" + _directory.FullName, launch.Arguments);
			Assert.Contains("--user=fixture-user", launch.Arguments);
			Assert.Contains("--flavor=2", launch.Arguments);
			Assert.Contains("--symbols=false", launch.Arguments);
			Assert.Contains("--label=Reviewed \"label\" & | $()", launch.Arguments);
			Assert.Contains("--jobs=2.5", launch.Arguments);
			Assert.Contains("--email=reviewed@example.test", launch.Arguments);
			Assert.Equal(Ticket, await File.ReadAllTextAsync(JourneyPaths.Ticket(_directory).FullName));
		}

		[Theory]
		[InlineData("--label", "", "Enter a value.")]
		[InlineData("--email", "not-an-email", "Enter a valid email address.")]
		[InlineData("--jobs", "not-a-number", "Enter a finite number.")]
		[InlineData("--jobs", "NaN", "Enter a finite number.")]
		public async Task Invalid_input_has_a_validation_message_and_never_enqueues_a_journey(string argument, string value, string expectedMessage)
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out RecordingRunner runner);
			Input(plan, argument).Text = value;

			await plan.ConfirmAsync();

			Assert.False(plan.CanConfirm);
			Assert.Equal(expectedMessage, Input(plan, argument).Error);
			Assert.Empty(coordinator.Enqueued);
			Assert.Null(runner.Launch);
			Assert.Empty(Directory.EnumerateFiles(_directory.FullName));
		}

		[Fact]
		public async Task Optional_combo_and_number_defaults_can_be_cleared()
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _);
			BoardingPassParameterViewModel flavor = Input(plan, "--flavor");
			flavor.SelectedChoice = flavor.Choices.Single(choice => choice.Value == null && choice.IsEnabled);
			Input(plan, "--jobs").Text = "";

			await plan.ConfirmAsync();

			Journey journey = Assert.Single(coordinator.Enqueued);
			BoardingPass pass = Assert.IsType<BoardingPass>(journey.Pass);
			IReadOnlyList<string> arguments = pass.Parameters.BuildArguments(journey.Context);
			Assert.DoesNotContain(arguments, argument => argument.StartsWith("--flavor=", StringComparison.Ordinal));
			Assert.DoesNotContain(arguments, argument => argument.StartsWith("--jobs=", StringComparison.Ordinal));
		}

		[Fact]
		public async Task Number_editing_uses_the_current_culture_and_serializes_invariantly()
		{
			CultureInfo previous = CultureInfo.CurrentCulture;
			try
			{
				CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("fr-FR");
				using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _);
				Assert.Equal("1,5", Input(plan, "--jobs").Text);
				Input(plan, "--jobs").Text = "2,75";
				await plan.ConfirmAsync();
				Journey journey = Assert.Single(coordinator.Enqueued);
				Assert.Contains("--jobs=2.75", Assert.IsType<BoardingPass>(journey.Pass).Parameters.BuildArguments(journey.Context));
			}
			finally
			{
				CultureInfo.CurrentCulture = previous;
			}
		}

		[Fact]
		public void Free_input_preserves_numeric_options_and_accepts_custom_text_and_clear()
		{
			BoardingPass pass = Parse("""{"version":"v0.02","parameters":{"--choice":{"type":"combobox","label":"Choice","freeInput":true,"default":2.5,"options":[{"label":"One","value":1}]}}}""");
			using FlightPlanViewModel plan = MakePlan(out _, out _, out _, pass);
			BoardingPassParameterViewModel input = Assert.Single(plan.Parameters);
			Assert.Equal(new ParameterNumber(2.5), input.Value);
			input.SelectedChoice = input.Choices.Single(choice => choice.Value == new ParameterNumber(1));
			Assert.Equal(new ParameterNumber(1), input.Value);
			input.Text = "Custom option";
			Assert.Null(input.SelectedChoice);
			Assert.Equal(new ParameterText("Custom option"), input.Value);
			Assert.True(input.IsValid);
			input.Text = "";
			Assert.Null(input.Value);
			Assert.True(input.IsValid);
		}

		[Fact]
		public async Task Unknown_identity_defaults_stay_editable_and_use_shared_validation()
		{
			BoardingPass pass = Parse("""{"version":"v0.02","parameters":{"--email":{"type":"email","label":"Email","default":"$(oidctoken:useremail)"}}}""");
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _, pass);
			BoardingPassParameterViewModel input = Assert.Single(plan.Parameters);
			Assert.Equal("$(oidctoken:useremail)", input.Text);
			Assert.False(plan.CanConfirm);
			input.Text = "entered@example.test";
			await plan.ConfirmAsync();
			Journey journey = Assert.Single(coordinator.Enqueued);
			Assert.Contains("--email=entered@example.test", pass.Parameters.BuildArguments(journey.Context));
		}

		[Fact]
		public void Disabled_options_and_dividers_cannot_replace_a_selection()
		{
			using FlightPlanViewModel plan = MakePlan(out _, out _, out _);
			BoardingPassParameterViewModel input = Input(plan, "--flavor");
			foreach (BoardingPassParameterChoice choice in input.Choices.Where(choice => !choice.IsEnabled))
			{
				input.SelectedChoice = choice;
				Assert.Equal(new ParameterNumber(1), input.Value);
			}
			Assert.Equal(2, input.Choices.Count(choice => !choice.IsEnabled));
		}

		[Fact]
		public async Task Cancellation_prevents_launch_and_a_second_session_starts_from_defaults()
		{
			BoardingPass pass = Parse(Ticket);
			using FlightPlanViewModel first = MakePlan(out RecordingCoordinator coordinator, out _, out _, pass);
			Input(first, "--label").Text = "Cancelled edit";
			bool closed = false;
			first.CloseRequested += () => closed = true;
			first.Cancel();
			await first.ConfirmAsync();
			Assert.True(closed);
			Assert.Empty(coordinator.Enqueued);
			using FlightPlanViewModel second = MakePlan(out _, out _, out _, pass);
			Assert.Equal("Default label", Input(second, "--label").Text);
			Assert.True(second.CanConfirm);
			Assert.NotSame(Input(first, "--label"), Input(second, "--label"));
		}

		[Fact]
		public void Disposing_detaches_parameter_notifications()
		{
			FlightPlanViewModel plan = MakePlan(out _, out _, out _);
			ConcurrentQueue<string?> changes = new ConcurrentQueue<string?>();
			plan.PropertyChanged += (_, args) => changes.Enqueue(args.PropertyName);
			plan.Dispose();
			changes.Clear();
			Input(plan, "--label").Text = "After close";
			Assert.Empty(changes);
			Assert.False(plan.CanConfirm);
		}

		[AvaloniaFact]
		public async Task The_rendered_form_binds_inputs_and_keeps_launch_outside_the_scroll_area()
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _);
			FlightPlanView view = new FlightPlanView { DataContext = plan };
			Window window = Show(view);
			try
			{
				DeployLegView deployView = Assert.Single(view.GetVisualDescendants().OfType<DeployLegView>());
				TextBox user = Assert.IsType<TextBox>(deployView.FindControl<TextBox>("PerforceUser"));
				Assert.True(user.IsReadOnly);
				Assert.Equal("fixture-user", user.Text);
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Build label *");
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "A label for this workspace.");
				Button launch = Assert.IsType<Button>(view.FindControl<Button>("LaunchButton"));
				ScrollViewer scroll = Assert.IsType<ScrollViewer>(view.FindControl<ScrollViewer>("FormScroll"));
				await plan.CheckInputsAsync();
				window.UpdateLayout();
				Assert.True(launch.IsEnabled);
				TextBox email = Editor(view, Input(plan, "--email"));
				email.SetCurrentValue(TextBox.TextProperty, "invalid");
				Assert.False(launch.IsEnabled);
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.IsVisible && text.Text == "Enter a valid email address.");
				email.SetCurrentValue(TextBox.TextProperty, "edited@example.test");
				Editor(view, Input(plan, "--label")).SetCurrentValue(TextBox.TextProperty, "Edited in view");
				Editor(view, Input(plan, "--jobs")).SetCurrentValue(TextBox.TextProperty, "4");
				CheckBox checkbox = Assert.Single(view.GetVisualDescendants().OfType<CheckBox>(), control => ReferenceEquals(control.DataContext, Input(plan, "--symbols")));
				checkbox.SetCurrentValue(CheckBox.IsCheckedProperty, false);
				ComboBox combo = Assert.Single(view.GetVisualDescendants().OfType<ComboBox>(), control => ReferenceEquals(control.DataContext, Input(plan, "--flavor")));
				combo.SetCurrentValue(ComboBox.SelectedItemProperty, Input(plan, "--flavor").Choices.Single(choice => choice.Value == new ParameterNumber(2)));
				window.UpdateLayout();
				await plan.CheckInputsAsync();
				window.UpdateLayout();
				Assert.True(launch.IsEnabled);
				Assert.True(scroll.Extent.Height > scroll.Viewport.Height);
				Assert.DoesNotContain(scroll, launch.GetVisualAncestors());
				Point before = Assert.IsType<Point>(launch.TranslatePoint(default, view));
				scroll.Offset = new Vector(0, scroll.Extent.Height);
				window.UpdateLayout();
				Assert.Equal(before, launch.TranslatePoint(default, view));
				window.Height = 360;
				window.UpdateLayout();
				Point footer = Assert.IsType<Point>(launch.TranslatePoint(default, view));
				Assert.True(footer.Y >= 0 && footer.Y + launch.Bounds.Height <= view.Bounds.Height);
				Assert.True(plan.CanConfirm);
				Assert.NotNull(launch.Command);
				Assert.True(launch.Command.CanExecute(null));
				Assert.True(launch.IsEffectivelyEnabled);
				await Assert.IsAssignableFrom<IAsyncRelayCommand>(launch.Command).ExecuteAsync(null);
				Journey journey = Assert.Single(coordinator.Enqueued);
				IReadOnlyList<string> args = Assert.IsType<BoardingPass>(journey.Pass).Parameters.BuildArguments(journey.Context);
				Assert.Contains("--email=edited@example.test", args);
				Assert.Contains("--label=Edited in view", args);
				Assert.Contains("--jobs=4", args);
				Assert.Contains("--symbols=false", args);
				Assert.Contains("--flavor=2", args);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaFact]
		public void Free_input_bindings_keep_selection_text_numeric_values_and_optional_clear_in_sync()
		{
			BoardingPass pass = Parse("""{"version":"v0.02","parameters":{"--choice":{"type":"combobox","label":"Choice","freeInput":true,"default":1,"options":[{"label":"One","value":1},{"label":"Two","value":2}]}}}""");
			using FlightPlanViewModel plan = MakePlan(out _, out _, out _, pass);
			FlightPlanView view = new FlightPlanView { DataContext = plan };
			Window window = Show(view);
			try
			{
				BoardingPassParameterViewModel input = Assert.Single(plan.Parameters);
				ComboBox combo = Assert.Single(view.GetVisualDescendants().OfType<ComboBox>(), control => ReferenceEquals(control.DataContext, input));
				TextBox editor = Editor(view, input);
				Assert.Equal("1", editor.Text);
				Assert.Same(input.SelectedChoice, combo.SelectedItem);
				BoardingPassParameterChoice two = input.Choices.Single(choice => choice.Value == new ParameterNumber(2));
				combo.SetCurrentValue(ComboBox.SelectedItemProperty, two);
				Assert.Equal("2", editor.Text);
				Assert.Equal(new ParameterNumber(2), input.Value);
				editor.SetCurrentValue(TextBox.TextProperty, "Custom value");
				Assert.Null(combo.SelectedItem);
				Assert.Equal(new ParameterText("Custom value"), input.Value);
				combo.SetCurrentValue(ComboBox.SelectedItemProperty, input.Choices.Single(choice => choice.Value == null));
				Assert.Equal("", editor.Text);
				Assert.Null(input.Value);
				combo.SetCurrentValue(ComboBox.SelectedItemProperty, two);
				Assert.Equal("2", editor.Text);
				Assert.Equal(new ParameterNumber(2), input.Value);
				Assert.True(plan.CanConfirm);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaFact]
		public void The_combo_renders_disabled_options_and_dividers_as_unselectable()
		{
			using FlightPlanViewModel plan = MakePlan(out _, out _, out _);
			FlightPlanView view = new FlightPlanView { DataContext = plan };
			Window window = Show(view);
			try
			{
				BoardingPassParameterViewModel input = Input(plan, "--flavor");
				ComboBox combo = Assert.Single(view.GetVisualDescendants().OfType<ComboBox>(), control => ReferenceEquals(control.DataContext, input));
				combo.BringIntoView();
				combo.IsDropDownOpen = true;
				Dispatcher.UIThread.RunJobs();
				window.UpdateLayout();
				foreach (BoardingPassParameterChoice choice in input.Choices.Where(choice => !choice.IsEnabled))
				{
					Control container = Assert.IsAssignableFrom<Control>(combo.ContainerFromItem(choice));
					Assert.False(container.IsEnabled);
				}
				combo.IsDropDownOpen = false;
			}
			finally
			{
				window.Close();
			}
		}

		static BoardingPassParameterViewModel Input(FlightPlanViewModel plan, string argument)
			=> plan.Parameters.Single(input => input.Definition.Argument == argument);

		static TextBox Editor(FlightPlanView view, BoardingPassParameterViewModel input)
			=> Assert.Single(view.GetVisualDescendants().OfType<TextBox>(), editor => editor.IsVisible && ReferenceEquals(editor.DataContext, input));

		static BoardingPass Parse(string json) => Assert.IsType<BoardingPass>(new BoardingPassParser().TryParsePackage("fixture", json));

		FlightPlanViewModel MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out RecordingRunner runner, BoardingPass? pass = null, IP4WorkspaceProvider? workspaces = null)
		{
			coordinator = new RecordingCoordinator();
			runner = new RecordingRunner();
			leg = new DeployLeg(workspaces ?? new EmptyWorkspaces(),
				new JsonConfig<UnrealOnboardSettings>(FileReference.Combine(_directory, "unused-settings.json")),
				new EmptyEnvironment(), new FakeToolService(_directory), runner, NullLogger<DeployLeg>.Instance)
			{
				Root = _directory.FullName,
				User = "fixture-user",
				Port = "ssl:fixture:1666",
				Client = "fixture-client",
			};
			return new FlightPlanViewModel(coordinator, "fixture", pass ?? Parse(Ticket),
				new[] { new ResolvedLeg(new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null), leg) });
		}

		[Theory]
		[InlineData("")]
		[InlineData("ssl:unreachable.invalid:1666")]
		public async Task Editing_server_keeps_workspaces_available_for_connection_recovery(string editedPort)
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _);
			P4Workspace workspace = new P4Workspace(leg.Client!, leg.Root!, null, leg.Port, leg.User);
			leg.Workspaces.Add(workspace);
			leg.SelectedWorkspace = workspace;
			await plan.CheckInputsAsync();
			Assert.True(plan.CanLaunch);

			leg.Port = editedPort;
			Assert.Same(workspace, Assert.Single(leg.Workspaces));
			Assert.Null(leg.SelectedWorkspace);
			Assert.False(plan.CanLaunch);
			if (editedPort.Length == 0)
			{
				await plan.CheckInputsAsync();
				Assert.False(plan.CanLaunch);
				Assert.Contains("Enter a Perforce server", leg.ValidationMessage);
				await plan.ConfirmAsync();
				Assert.False(plan.CanConfirm);
			}

			leg.SelectedWorkspace = workspace;
			Assert.Equal(workspace.Port, leg.Port);
			Assert.Same(workspace, Assert.Single(leg.Workspaces));
			await plan.CheckInputsAsync();
			Assert.True(plan.CanLaunch);
			Assert.Null(leg.ValidationMessage);
		}

		static Window Show(Control view)
		{
			Application app = Assert.IsAssignableFrom<Application>(Application.Current);
			FluentAvaloniaTheme theme = new FluentAvaloniaTheme();
			app.Styles.Add(theme);
			Window window = new Window { Width = 520, Height = 520, Content = view };
			window.Closed += (_, _) => app.Styles.Remove(theme);
			window.Show();
			window.UpdateLayout();
			Dispatcher.UIThread.RunJobs();
			return window;
		}

		[Theory]
		[InlineData("")]
		[InlineData("____________")]
		[InlineData("two words")]
		public async Task Invalid_workspace_names_do_not_create_a_journey(string name)
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _);
			leg.Client = name;
			await plan.ConfirmAsync();
			Assert.False(plan.CanConfirm);
			Assert.NotNull(leg.ValidationMessage);
			Assert.Empty(coordinator.Enqueued);
		}

		[Theory]
		[InlineData("   ")]
		[InlineData("D:/")]
		[InlineData("D:relative")]
		[InlineData("relative/folder")]
		[InlineData("D:/invalid?folder")]
		[InlineData(@"\\?\D:\workspace")]
		[InlineData(@"\\.\D:\workspace")]
		public async Task Invalid_workspace_paths_do_not_create_a_journey(string root)
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _);
			leg.Root = root;
			await plan.ConfirmAsync();
			Assert.False(plan.CanConfirm);
			Assert.NotNull(leg.ValidationMessage);
			Assert.Empty(coordinator.Enqueued);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task An_existing_file_is_rejected_before_querying_Perforce_or_creating_a_journey(bool trailingSeparator)
		{
			CheckedWorkspaces provider = new CheckedWorkspaces();
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			string file = Path.Combine(_directory.FullName, "existing-file");
			await File.WriteAllTextAsync(file, "fixture");
			leg.Root = trailingSeparator ? file + Path.DirectorySeparatorChar : file;
			await plan.ConfirmAsync();
			Assert.Contains("not an existing file", leg.ValidationMessage);
			Assert.Equal(0, provider.Calls);
			Assert.Empty(coordinator.Enqueued);
		}

		[Theory]
		[InlineData("NUL/child", true)]
		[InlineData("con.txt", true)]
		[InlineData("conin$/child", true)]
		[InlineData("CONOUT$", true)]
		[InlineData("COM1/child", true)]
		[InlineData("COM1 .txt", true)]
		[InlineData("LPT9.log", true)]
		[InlineData("COM\u00b9/child", true)]
		[InlineData("console/child", false)]
		[InlineData("COM10", false)]
		public async Task Device_name_restrictions_apply_only_on_Windows_before_journey_creation(string path, bool reserved)
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _);
			leg.Root = Path.Combine(_directory.FullName, path);
			await plan.ConfirmAsync();
			bool rejected = reserved && OperatingSystem.IsWindows();
			Assert.Equal(rejected ? 0 : 1, coordinator.Enqueued.Count);
			Assert.Equal(rejected, leg.ValidationMessage != null);
		}

		[Fact]
		public async Task Overlapping_roots_are_rejected_before_journey_creation()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces { Workspaces = new[] { new P4Workspace("existing", _directory.FullName, null) } };
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			leg.Root = Path.Combine(_directory.FullName, "child");
			await plan.ConfirmAsync();
			Assert.Contains("overlaps workspace 'existing'", leg.ValidationMessage);
			Assert.Empty(coordinator.Enqueued);
		}

		[AvaloniaFact]
		public async Task Switching_to_path_releases_selection_but_still_rejects_moving_an_existing_workspace()
		{
			P4Workspace workspace = new P4Workspace("existing", _directory.FullName, null);
			CheckedWorkspaces provider = new CheckedWorkspaces { Workspaces = new[] { workspace } };
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			leg.WorkspaceTabIndex = 1;
			await WaitForWorkspaceLoadAsync(leg);
			leg.SelectedWorkspace = workspace;
			leg.Root = Path.Combine(_directory.FullName, "relocated");
			Assert.False(plan.CanConfirm);
			await plan.ConfirmAsync();
			Assert.Empty(coordinator.Enqueued);
			leg.WorkspaceTabIndex = 0;
			Assert.Null(leg.SelectedWorkspace);
			Assert.Equal("existing", leg.Client);
			Assert.Equal(Path.Combine(_directory.FullName, "relocated"), leg.Root);
			Assert.Equal("ssl:fixture:1666", leg.Port);
			Assert.Equal("fixture-user", leg.User);
			Assert.True(plan.CanConfirm);
			await plan.ConfirmAsync();
			Assert.Contains("different root", leg.ValidationMessage);
			Assert.Empty(coordinator.Enqueued);
			leg.SelectedWorkspace = workspace;
			await plan.ConfirmAsync();
			Assert.Single(coordinator.Enqueued);
		}

		[Fact]
		public async Task Perforce_unavailability_keeps_the_form_open_and_allows_retry()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces { Unavailable = true };
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			await plan.ConfirmAsync();
			Assert.Contains("Could not verify", leg.ValidationMessage);
			Assert.Empty(coordinator.Enqueued);
			Assert.True(plan.CanConfirm);
			provider.Unavailable = false;
			await plan.ConfirmAsync();
			Assert.Single(coordinator.Enqueued);
			Assert.Null(leg.ValidationMessage);
		}

		[Fact]
		public async Task Validation_uses_the_entered_connection_and_blocks_duplicate_launches()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces { Gate = new TaskCompletionSource() };
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			leg.Port = "ssl:chosen:1666";
			leg.User = "chosen-user";
			Task confirming = plan.ConfirmAsync();
			await provider.ValidationStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.True(plan.IsValidating);
			Assert.False(plan.CanConfirm);
			Assert.Empty(coordinator.Enqueued);
			Assert.Equal((leg.Port, leg.User, leg.Client, leg.Root), provider.Request);
			await plan.ConfirmAsync();
			Assert.Equal(1, provider.Calls);
			provider.Gate.SetResult();
			await confirming;
			Assert.Single(coordinator.Enqueued);
		}

		[Fact]
		public async Task Workspace_refresh_does_not_discard_a_launch_with_unchanged_inputs()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces
			{
				Gate = new TaskCompletionSource(),
				ListGate = new TaskCompletionSource()
			};
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			TaskCompletionSource refreshed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			leg.PropertyChanged += (_, e) =>
			{
				if (e.PropertyName == nameof(DeployLeg.CanRefreshWorkspaces) && leg.CanRefreshWorkspaces)
				{
					refreshed.TrySetResult();
				}
			};
			leg.RefreshWorkspacesCommand.Execute(null);
			Task confirming = plan.ConfirmAsync();
			await provider.ValidationStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.True(plan.IsValidating);
			Assert.True(leg.IsLoadingWorkspaces);
			provider.ListGate.SetResult();
			await refreshed.Task.WaitAsync(TimeSpan.FromSeconds(5));
			provider.Gate.SetResult();
			await confirming;
			Assert.Single(coordinator.Enqueued);
		}

		[Fact]
		public async Task Editing_then_restoring_workspace_input_still_requires_a_new_confirmation()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces { Gate = new TaskCompletionSource() };
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			string? originalRoot = leg.Root;
			Task confirming = plan.ConfirmAsync();
			await provider.ValidationStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			leg.Root = Path.Combine(_directory.FullName, "changed");
			leg.Root = originalRoot;
			provider.Gate.SetResult();
			await confirming;
			Assert.Empty(coordinator.Enqueued);
			await plan.ConfirmAsync();
			Assert.Single(coordinator.Enqueued);
		}

		[Fact]
		public async Task Editing_a_parameter_during_validation_requires_a_new_confirmation()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces { Gate = new TaskCompletionSource() };
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _, workspaces: provider);
			Task confirming = plan.ConfirmAsync();
			await provider.ValidationStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Input(plan, "--label").Text = "Changed while checking";
			provider.Gate.SetResult();
			await confirming;
			Assert.Empty(coordinator.Enqueued);
			await plan.ConfirmAsync();
			Journey journey = Assert.Single(coordinator.Enqueued);
			Assert.Contains("--label=Changed while checking", Assert.IsType<BoardingPass>(journey.Pass).Parameters.BuildArguments(journey.Context));
		}

		[Fact]
		public async Task Cancelling_ends_pending_validation_without_waiting_for_Perforce()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces { Gate = new TaskCompletionSource() };
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _, workspaces: provider);
			Task confirming = plan.ConfirmAsync();
			await provider.ValidationStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.True(plan.IsValidating);
			plan.Cancel();
			await confirming.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.Empty(coordinator.Enqueued);
			Assert.False(plan.IsValidating);
		}

		[AvaloniaFact]
		public async Task Restoring_an_overlapping_root_shows_feedback_before_launch()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces
			{
				Workspaces = new[] { new P4Workspace("nested-workspace", Path.Combine(_directory.FullName, "child"), null) }
			};
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			FlightPlanView view = new FlightPlanView { DataContext = plan };
			Window window = Show(view);
			try
			{
				Button launch = Assert.IsType<Button>(view.FindControl<Button>("LaunchButton"));
				Assert.False(launch.IsEnabled);
				await WaitForInputCheckAsync(plan);
				Assert.Contains("overlaps workspace 'nested-workspace'", leg.ValidationMessage);
				Assert.False(launch.IsEnabled);
				leg.Root = "";
				Assert.Equal("Enter a workspace root folder.", leg.ValidationMessage);
				leg.Root = _directory.FullName;
				Assert.True(plan.IsCheckingInputs);
				Assert.False(launch.IsEnabled);
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.IsVisible && text.Text == "Checking workspace…");
				await WaitForInputCheckAsync(plan);
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.IsVisible && text.Text == leg.ValidationMessage);
				Assert.Contains("overlaps workspace 'nested-workspace'", leg.ValidationMessage);
				Assert.False(launch.IsEnabled);
				leg.Root = Path.Combine(Path.GetTempPath(), $"uc-independent-{Guid.NewGuid():N}");
				Assert.False(launch.IsEnabled);
				await WaitForInputCheckAsync(plan);
				Assert.True(launch.IsEnabled);
				Assert.Null(leg.ValidationMessage);
				Assert.Empty(coordinator.Enqueued);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaFact]
		public async Task A_late_check_cannot_replace_the_current_workspace_result()
		{
			TaskCompletionSource gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			CheckedWorkspaces provider = new CheckedWorkspaces
			{
				IgnoreCancellation = true,
				Workspaces = new[] { new P4Workspace("nested", Path.Combine(_directory.FullName, "child"), null) }
			};
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			await WaitForInputCheckAsync(plan);
			int initialCalls = provider.Calls;
			provider.ValidationStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			provider.Gate = gate;
			Task previous = plan.CheckInputsAsync();
			await provider.ValidationStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			provider.Gate = null;
			leg.Root = Path.Combine(Path.GetTempPath(), $"uc-newer-{Guid.NewGuid():N}");
			await WaitForInputCheckAsync(plan);
			Assert.True(plan.CanLaunch);
			gate.SetResult();
			await previous.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.True(plan.CanLaunch);
			Assert.Null(leg.ValidationMessage);
			Assert.Equal(initialCalls + 2, provider.Calls);
			Assert.Empty(coordinator.Enqueued);
		}

		[Fact]
		public async Task Retrying_an_automatic_check_keeps_the_final_launch_safeguard()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces { Unavailable = true };
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			await WaitForInputCheckAsync(plan);
			Assert.False(plan.CanLaunch);
			Assert.True(plan.ShowValidationRetry);
			Assert.Contains("Could not verify", leg.ValidationMessage);
			provider.Unavailable = false;
			await plan.CheckInputsAsync();
			Assert.True(plan.CanLaunch);
			provider.Workspaces = new[] { new P4Workspace("created-elsewhere", Path.Combine(_directory.FullName, "child"), null) };
			await plan.ConfirmAsync();
			Assert.Contains("overlaps workspace 'created-elsewhere'", leg.ValidationMessage);
			Assert.False(plan.CanLaunch);
			Assert.True(plan.ShowValidationRetry);
			Assert.Empty(coordinator.Enqueued);
		}


		[AvaloniaTheory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Workspace_review_shows_all_three_states_and_blocks_launch_until_opened_files_are_resolved(bool darkTheme)
		{
			CheckedWorkspaces provider = new CheckedWorkspaces();
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			P4Workspace sameStream = new P4Workspace(leg.Client!, leg.Root!, leg.TargetStream, leg.Port, leg.User);
			P4Workspace differentStream = sameStream with { Stream = "//Fixture/Previous" };
			FlightPlanView view = new FlightPlanView { DataContext = plan };
			Window window = Show(view);
			window.Width = 460;
			window.RequestedThemeVariant = darkTheme ? Avalonia.Styling.ThemeVariant.Dark : Avalonia.Styling.ThemeVariant.Light;
			try
			{
				Button launch = Assert.IsType<Button>(view.FindControl<Button>("LaunchButton"));
				FAInfoBar notice = Assert.Single(view.GetVisualDescendants().OfType<FAInfoBar>(), infoBar => infoBar.Name == "WorkspaceReuseNotice");
				provider.Result = new P4WorkspaceValidation(null, sameStream);
				await plan.CheckInputsAsync();
				window.UpdateLayout();
				Assert.Null(leg.SelectedWorkspace);
				Assert.True(notice.IsOpen);
				Assert.False(notice.IsClosable);
				Assert.Equal(FAInfoBarSeverity.Warning, notice.Severity);
				Assert.True(launch.IsEnabled);
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Reuse workspace and launch");
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == sameStream.Name && text.IsEffectivelyVisible);
				Assert.False(leg.IsChangingWorkspaceStream);

				provider.Result = new P4WorkspaceValidation(null, differentStream);
				await plan.CheckInputsAsync();
				Assert.True(leg.IsChangingWorkspaceStream);
				Assert.Equal("//Fixture/Previous", leg.CurrentWorkspaceStream);
				Assert.True(launch.IsEnabled);

				provider.Result = new P4WorkspaceValidation(null, differentStream, true);
				await plan.ConfirmAsync();
				window.UpdateLayout();
				Assert.True(leg.IsWorkspaceReuseBlocked);
				Assert.Contains(launch.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Resolve opened files");
				Assert.False(launch.IsEnabled);
				Assert.Contains("has opened files", leg.WorkspaceReuseMessage);
				Assert.Equal(FAInfoBarSeverity.Error, notice.Severity);
				foreach (double width in new[] { 460.0, 820.0 })
				{
					window.Width = width;
					window.UpdateLayout();
					Assert.True(notice.Bounds.Width > 0 && notice.Bounds.Width <= window.Width);
					foreach (TextBlock text in notice.GetVisualDescendants().OfType<TextBlock>().Where(text => text.IsEffectivelyVisible && !string.IsNullOrEmpty(text.Text)))
					{
						Assert.Equal(Avalonia.Media.TextWrapping.Wrap, text.TextWrapping);
						Point origin = Assert.IsType<Point>(text.TranslatePoint(default, notice));
						Assert.True(origin.X + text.Bounds.Width <= notice.Bounds.Width - 10, "Notice text must retain a right inset.");
						Assert.True(origin.Y + text.Bounds.Height <= notice.Bounds.Height - 10, "Notice text must retain a bottom inset.");
						Assert.True(text.TextLayout.Height <= text.Bounds.Height + 1, "All wrapped notice lines must fit.");
					}
				}
				Assert.Empty(coordinator.Enqueued);

				leg.SelectedWorkspace = differentStream;
				provider.Result = new P4WorkspaceValidation(null, differentStream);
				await plan.CheckInputsAsync();
				Assert.True(launch.IsEnabled);
				Assert.Equal(FAInfoBarSeverity.Warning, notice.Severity);
				await plan.ConfirmAsync();
				Assert.Single(coordinator.Enqueued);
			}
			finally
			{
				window.Close();
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Changed_workspace_details_require_review_before_launch(bool previouslyExisted)
		{
			CheckedWorkspaces provider = new CheckedWorkspaces();
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			P4Workspace workspace = new P4Workspace(leg.Client!, leg.Root!, leg.TargetStream, leg.Port, leg.User);
			provider.Result = new P4WorkspaceValidation(null, previouslyExisted ? workspace : null);
			await plan.CheckInputsAsync();
			Assert.True(plan.CanLaunch);

			provider.Result = new P4WorkspaceValidation(null, workspace with { Stream = "//Fixture/Previous" });
			await plan.ConfirmAsync();
			Assert.Empty(coordinator.Enqueued);
			Assert.True(leg.IsChangingWorkspaceStream);
			Assert.Contains("Workspace details changed", plan.InputValidationMessage);
			Assert.True(plan.CanLaunch);

			await plan.ConfirmAsync();
			Assert.Single(coordinator.Enqueued);
		}

		[Theory]
		[InlineData(StringComparison.OrdinalIgnoreCase, false)]
		[InlineData(StringComparison.Ordinal, true)]
		public async Task Reuse_notice_uses_the_servers_stream_case_rules(StringComparison comparison, bool changesStream)
		{
			CheckedWorkspaces provider = new CheckedWorkspaces();
			using FlightPlanViewModel plan = MakePlan(out _, out DeployLeg leg, out _, workspaces: provider);
			provider.Result = new P4WorkspaceValidation(null, new P4Workspace(leg.Client!, leg.Root!, "//fixture/main"), StreamComparison: comparison);
			await plan.CheckInputsAsync();
			Assert.Equal(changesStream, leg.IsChangingWorkspaceStream);
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public async Task Refresh_rechecks_an_unchanged_selection_and_restores_the_reuse_notice(bool hasOpenedFiles)
		{
			CheckedWorkspaces provider = new CheckedWorkspaces();
			using FlightPlanViewModel plan = MakePlan(out _, out DeployLeg leg, out _, workspaces: provider);
			P4Workspace workspace = new P4Workspace(leg.Client!, leg.Root!, "//Fixture/Previous", leg.Port, leg.User);
			provider.Workspaces = new[] { workspace };
			provider.Result = new P4WorkspaceValidation(null, workspace, hasOpenedFiles);
			leg.SelectedWorkspace = workspace;
			await plan.CheckInputsAsync();
			Assert.True(leg.IsReusingWorkspace);

			int checksBeforeRefresh = provider.Calls;
			leg.RefreshWorkspacesCommand.Execute(null);
			await WaitForWorkspaceLoadAsync(leg);
			await WaitForInputCheckAsync(plan);
			Assert.True(provider.Calls > checksBeforeRefresh);
			Assert.True(leg.IsReusingWorkspace);
			Assert.Equal(hasOpenedFiles, leg.IsWorkspaceReuseBlocked);
			Assert.Equal(!hasOpenedFiles, plan.CanLaunch);
		}

		[Fact]
		public async Task Retried_journeys_check_the_boarding_pass_target_stream_before_reusing_the_workspace()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces();
			using FlightPlanViewModel defaults = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			FlightPlanContext saved = new FlightPlanContext();
			leg.SeedContext(saved);
			defaults.Dispose();
			// Require retry construction to supply the boarding pass stream.
			leg.TargetStream = null;
			provider.Result = new P4WorkspaceValidation(null, new P4Workspace(leg.Client!, leg.Root!, "//Fixture/Previous"), true);
			using FlightPlanViewModel retry = new FlightPlanViewModel(coordinator, defaults.Identifier, defaults.Package, defaults.Legs, retryInputs: saved);
			await retry.CheckInputsAsync();
			Assert.Equal(Assert.IsType<BoardingPass>(defaults.Package).Stream, provider.TargetStream);
			Assert.True(retry.IsRetry);
			Assert.True(leg.IsWorkspaceReuseBlocked);
			await retry.ConfirmAsync();
			Assert.Empty(coordinator.Enqueued);
		}

		[Fact]
		public async Task Editing_inputs_clears_the_reuse_notice_and_discards_a_late_blocked_result()
		{
			CheckedWorkspaces provider = new CheckedWorkspaces { IgnoreCancellation = true };
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out _, workspaces: provider);
			provider.Result = new P4WorkspaceValidation(null, new P4Workspace(leg.Client!, leg.Root!, "//Fixture/Previous"));
			await plan.CheckInputsAsync();
			Assert.True(leg.IsReusingWorkspace);

			provider.Result = provider.Result with { HasOpenedFiles = true };
			TaskCompletionSource gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			provider.Gate = gate;
			provider.ValidationStarted = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Task previous = plan.CheckInputsAsync();
			await provider.ValidationStarted.Task.WaitAsync(TimeSpan.FromSeconds(5));
			leg.Client = "new-workspace";
			leg.Root = Path.Combine(_directory.FullName, "new-workspace");
			Assert.False(leg.IsReusingWorkspace);
			Assert.Equal("Launch", plan.LaunchButtonText);
			provider.Gate = null;
			provider.Result = new P4WorkspaceValidation(null);
			await plan.CheckInputsAsync();
			gate.SetResult();
			await previous.WaitAsync(TimeSpan.FromSeconds(5));
			Assert.False(leg.IsReusingWorkspace);
			Assert.True(plan.CanLaunch);
			Assert.Empty(coordinator.Enqueued);
		}

		static async Task WaitForWorkspaceLoadAsync(DeployLeg leg)
		{
			TaskCompletionSource completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			void Changed(object? sender, System.ComponentModel.PropertyChangedEventArgs args)
			{
				if (!leg.IsLoadingWorkspaces)
				{
					completed.TrySetResult();
				}
			}
			leg.PropertyChanged += Changed;
			try
			{
				if (!leg.IsLoadingWorkspaces)
				{
					completed.TrySetResult();
				}
				await completed.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				leg.PropertyChanged -= Changed;
			}
		}

		static async Task WaitForInputCheckAsync(FlightPlanViewModel plan)
		{
			TaskCompletionSource completed = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			void Changed(object? sender, System.ComponentModel.PropertyChangedEventArgs args)
			{
				if (!plan.IsCheckingInputs)
				{
					completed.TrySetResult();
				}
			}
			plan.PropertyChanged += Changed;
			try
			{
				if (!plan.IsCheckingInputs)
				{
					completed.TrySetResult();
				}
				await completed.Task.WaitAsync(TimeSpan.FromSeconds(5));
			}
			finally
			{
				plan.PropertyChanged -= Changed;
			}
		}

		sealed class CheckedWorkspaces : IP4WorkspaceProvider
		{
			public IReadOnlyList<P4Workspace> Workspaces { get; set; } = Array.Empty<P4Workspace>();
			public TaskCompletionSource? Gate { get; set; }
			public TaskCompletionSource? ListGate { get; set; }
			public TaskCompletionSource ValidationStarted { get; set; } = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			public bool Unavailable { get; set; }
			public bool IgnoreCancellation { get; set; }
			public P4WorkspaceValidation? Result { get; set; }
			public string? TargetStream { get; private set; }
			readonly ConcurrentQueue<(string? Port, string? User, string Client, string Root)> _requests = new();
			public int Calls => _requests.Count;
			public (string? Port, string? User, string Client, string Root) Request => _requests.LastOrDefault();

			public async Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
			{
				if (ListGate != null)
				{
					await ListGate.Task.WaitAsync(ct);
				}
				return new P4WorkspaceList(Workspaces, port, user);
			}

			public async Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
			{
				_requests.Enqueue((port, user, client, root));
				TargetStream = targetStream;
				P4WorkspaceValidation? result = Result;
				TaskCompletionSource? gate = Gate;
				ValidationStarted.TrySetResult();
				if (gate != null)
				{
					await (IgnoreCancellation ? gate.Task : gate.Task.WaitAsync(ct));
				}
				if (Unavailable)
				{
					throw new IOException("Fixture connection unavailable.");
				}
				return result ?? new P4WorkspaceValidation(WorkspaceValidation.ValidateExisting(client, root, Workspaces));
			}
		}

		sealed class EmptyEnvironment : IPerforceEnvironment
		{
			public string? GetValue(string name) => null;
			public IReadOnlyDictionary<string, string> GetAllVariables() => ReadOnlyDictionary<string, string>.Empty;
		}

		sealed class EmptyWorkspaces : IP4WorkspaceProvider
		{
			public Task<P4WorkspaceValidation> ValidateWorkspaceAsync(string? port, string? user, string client, string root, string? targetStream, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceValidation(null));

			public Task<P4WorkspaceList> GetWorkspacesAsync(string? port, string? user, CancellationToken ct)
				=> Task.FromResult(new P4WorkspaceList(Array.Empty<P4Workspace>(), port, user));
		}

		sealed class FakeToolService(DirectoryReference directory) : IHordeToolService
		{
			public Task<ResolvedTool> ResolveAsync(string toolId, string? pinnedDeploymentId, CancellationToken ct)
				=> Task.FromResult(new ResolvedTool(toolId, directory, "fixture", "1.0"));
			public Task<IReadOnlyList<CachedTool>> ListCachedAsync(CancellationToken ct) => throw new NotSupportedException();
			public Task DeleteAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
		}

		sealed class RecordingRunner : IProcessRunner
		{
			public IAwaitableLaunchBlock? Launch { get; private set; }
			public void Start(ILaunchBlock launch) => throw new NotSupportedException();
			public IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch)
			{
				Launch = launch;
				return new CompletedHandle();
			}
		}

		sealed class CompletedHandle : IAwaitableProcessHandle
		{
			public Task<int> WaitForExitAsync(CancellationToken ct) => Task.FromResult(0);
			public ValueTask DisposeAsync() => default;
		}

		sealed class DiscardOutput : IOutputWriter
		{
			public void Write(OutputLine line) { }
		}

		sealed class RecordingCoordinator : IUnrealOnboardCoordinator
		{
			public List<Journey> Enqueued { get; } = new List<Journey>();
			public IReadOnlyList<Journey> Active => Enqueued;
			public event Action<Journey>? StateChanged { add { } remove { } }
			public event Action? CatalogChanged { add { } remove { } }
			public event Action<Journey>? JourneyAdded { add { } remove { } }
			public IReadOnlyList<JourneySummary> History => Array.Empty<JourneySummary>();
			public event Action? HistoryChanged { add { } remove { } }
			public Task RefreshHistoryAsync(CancellationToken ct) => Task.CompletedTask;
			public Journey? LoadPastJourney(string journeyId) => null;
			public void OpenJourneyLogLocation(string journeyId) { }
			public void OpenJourneysRootLocation() { }
			public IReadOnlyCollection<string> Favorites => Array.Empty<string>();
			public void SaveFavorites(IEnumerable<string> identifiers) { }
			public bool DiscoverFeaturedExpanded { get; set; }
			public bool DiscoverFavoritesExpanded { get; set; }
			public string DeployToolId { get; set; } = "fixture";
			public string? DeployToolPinnedDeploymentId { get; set; }
			public Task<IReadOnlyList<CachedTool>> ListCachedToolsAsync(CancellationToken ct) => throw new NotSupportedException();
			public Task DeleteCachedToolAsync(string toolId, string deploymentId, CancellationToken ct) => throw new NotSupportedException();
			public async IAsyncEnumerable<CatalogEntry> GetCatalogAsync([EnumeratorCancellation] CancellationToken ct) { await Task.CompletedTask; yield break; }
			public Task<HydratedCard?> HydrateAsync(string identifier, CancellationToken ct) => throw new NotSupportedException();
			public Task<byte[]?> FetchImageAsync(PackageRef imageRef, CancellationToken ct) => throw new NotSupportedException();
			public Task<TravelPackage> ResolveAsync(string identifier, CancellationToken ct) => throw new NotSupportedException();
			public CatalogEntry? IngestFile(string filePath) => null;
			public IReadOnlyList<CatalogEntry> AddedFilePasses => Array.Empty<CatalogEntry>();
			public void RemoveFile(string identifier) { }
			public void RefreshCatalog() { }
			public void Enqueue(Journey journey) => Enqueued.Add(journey);
			public void Cancel(string journeyId) { }
		}

		public void Dispose()
		{
			DirectoryReference.Delete(_directory, true);
			GC.SuppressFinalize(this);
		}
	}
}
