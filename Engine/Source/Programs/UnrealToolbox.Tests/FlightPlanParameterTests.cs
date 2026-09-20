// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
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
using EpicGames.Core;
using EpicGames.Perforce;
using FluentAvalonia.Styling;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealToolbox;
using UnrealToolbox.Plugins.UnrealOnboard;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class FlightPlanParameterTests : IDisposable
	{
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

			plan.Confirm();
			Journey journey = Assert.Single(coordinator.Enqueued);
			Input(plan, "--label").Text = "Later edit";
			plan.Confirm();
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
		public void Invalid_input_has_a_validation_message_and_never_enqueues_a_journey(string argument, string value, string expectedMessage)
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out RecordingRunner runner);
			Input(plan, argument).Text = value;

			plan.Confirm();

			Assert.False(plan.CanConfirm);
			Assert.Equal(expectedMessage, Input(plan, argument).Error);
			Assert.Empty(coordinator.Enqueued);
			Assert.Null(runner.Launch);
			Assert.Empty(Directory.EnumerateFiles(_directory.FullName));
		}

		[Fact]
		public void Optional_combo_and_number_defaults_can_be_cleared()
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _);
			BoardingPassParameterViewModel flavor = Input(plan, "--flavor");
			flavor.SelectedChoice = flavor.Choices.Single(choice => choice.Value == null && choice.IsEnabled);
			Input(plan, "--jobs").Text = "";

			plan.Confirm();

			Journey journey = Assert.Single(coordinator.Enqueued);
			BoardingPass pass = Assert.IsType<BoardingPass>(journey.Pass);
			IReadOnlyList<string> arguments = pass.Parameters.BuildArguments(journey.Context);
			Assert.DoesNotContain(arguments, argument => argument.StartsWith("--flavor=", StringComparison.Ordinal));
			Assert.DoesNotContain(arguments, argument => argument.StartsWith("--jobs=", StringComparison.Ordinal));
		}

		[Fact]
		public void Number_editing_uses_the_current_culture_and_serializes_invariantly()
		{
			CultureInfo previous = CultureInfo.CurrentCulture;
			try
			{
				CultureInfo.CurrentCulture = CultureInfo.GetCultureInfo("fr-FR");
				using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _);
				Assert.Equal("1,5", Input(plan, "--jobs").Text);
				Input(plan, "--jobs").Text = "2,75";
				plan.Confirm();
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
		public void Unknown_identity_defaults_stay_editable_and_use_shared_validation()
		{
			BoardingPass pass = Parse("""{"version":"v0.02","parameters":{"--email":{"type":"email","label":"Email","default":"$(oidctoken:useremail)"}}}""");
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _, pass);
			BoardingPassParameterViewModel input = Assert.Single(plan.Parameters);
			Assert.Equal("$(oidctoken:useremail)", input.Text);
			Assert.False(plan.CanConfirm);
			input.Text = "entered@example.test";
			plan.Confirm();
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
		public void Cancellation_prevents_launch_and_a_second_session_starts_from_defaults()
		{
			BoardingPass pass = Parse(Ticket);
			using FlightPlanViewModel first = MakePlan(out RecordingCoordinator coordinator, out _, out _, pass);
			Input(first, "--label").Text = "Cancelled edit";
			bool closed = false;
			first.CloseRequested += () => closed = true;
			first.Cancel();
			first.Confirm();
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
			List<string?> changes = new List<string?>();
			plan.PropertyChanged += (_, args) => changes.Add(args.PropertyName);
			plan.Dispose();
			Input(plan, "--label").Text = "After close";
			Assert.Empty(changes);
			Assert.False(plan.CanConfirm);
		}

		[AvaloniaFact]
		public void The_rendered_form_binds_inputs_and_keeps_launch_outside_the_scroll_area()
		{
			using FlightPlanViewModel plan = MakePlan(out RecordingCoordinator coordinator, out _, out _);
			FlightPlanView view = new FlightPlanView { DataContext = plan };
			Window window = Show(view);
			try
			{
				Assert.Single(view.GetVisualDescendants().OfType<DeployLegView>());
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "Build label *");
				Assert.Contains(view.GetVisualDescendants().OfType<TextBlock>(), text => text.Text == "A label for this workspace.");
				Button launch = Assert.IsType<Button>(view.FindControl<Button>("LaunchButton"));
				ScrollViewer scroll = Assert.IsType<ScrollViewer>(view.FindControl<ScrollViewer>("FormScroll"));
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
				launch.Command.Execute(null);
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

		FlightPlanViewModel MakePlan(out RecordingCoordinator coordinator, out DeployLeg leg, out RecordingRunner runner, BoardingPass? pass = null)
		{
			coordinator = new RecordingCoordinator();
			runner = new RecordingRunner();
			leg = new DeployLeg(new EmptyWorkspaces(),
				new JsonConfig<UnrealOnboardSettings>(FileReference.Combine(_directory, "unused-settings.json")),
				new EmptyEnvironment(), new FakeToolService(_directory), runner, NullLogger<DeployLeg>.Instance)
			{
				Root = _directory.FullName,
				User = "fixture-user",
			};
			return new FlightPlanViewModel(coordinator, "fixture", pass ?? Parse(Ticket),
				new[] { new ResolvedLeg(new DeclaredLeg("deploy", "deploy", Array.Empty<string>(), null), leg) });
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

		sealed class EmptyEnvironment : IPerforceEnvironment
		{
			public string? GetValue(string name) => null;
		}

		sealed class EmptyWorkspaces : IP4WorkspaceProvider
		{
			public Task<IReadOnlyList<P4Workspace>> GetWorkspacesAsync(CancellationToken ct)
				=> Task.FromResult<IReadOnlyList<P4Workspace>>(Array.Empty<P4Workspace>());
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
