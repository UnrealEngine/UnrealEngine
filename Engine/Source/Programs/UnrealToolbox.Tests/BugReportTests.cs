// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Headless;
using Avalonia.Headless.XUnit;
using Avalonia.Input;
using Avalonia.Input.Raw;
using Avalonia.Interactivity;
using Avalonia.Threading;
using FluentAvalonia.Styling;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealToolbox.Tests
{
	[Collection(AvaloniaDispatcherCollection.Name)]
	public class BugReportTests
	{
		[AvaloniaFact]
		public void AboutOpensOneReportWindowWithoutSendingAnything()
		{
			Host host = new Host();
			Sender sender = new Sender();
			BugReportPresenter presenter = new BugReportPresenter(sender, host, NullLogger<BugReportViewModel>.Instance);
			using ServiceProvider services = new ServiceCollection()
				.AddSingleton<IToolboxPluginHost>(host)
				.AddSingleton<IBugReportSender>(sender)
				.AddSingleton(presenter)
				.BuildServiceProvider();
			AboutPage page = new AboutPage(new SettingsContext(null, services));
			Button report = Assert.IsType<Button>(page.FindControl<Button>("_reportBugButton"));

			Assert.True(report.IsVisible);
			report.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
			presenter.Open();

			Assert.IsType<BugReportView>(host.Content);
			Assert.Equal("Report bug", host.Title);
			Assert.Equal(1, host.Shown);
			Assert.Equal(1, host.Window.Activations);
			Assert.Equal(0, sender.Calls);
			host.Window.Close();
		}

		[AvaloniaFact]
		public void AboutOmitsReportingWhenNoSenderIsRegistered()
		{
			AboutPage page = new AboutPage();
			Assert.False(Assert.IsType<Button>(page.FindControl<Button>("_reportBugButton")).IsVisible);
		}

		[AvaloniaFact]
		public async Task ReportFormRequiresTextAndItsSendButtonSubmitsTheDraft()
		{
			Sender sender = new Sender();
			using BugReportViewModel model = CreateModel(sender);
			Window window = CreateWindow(model);
			BugReportView view = Assert.IsType<BugReportView>(window.Content);
			window.Show();
			try
			{
				Button send = Assert.IsType<Button>(view.FindControl<Button>("_sendButton"));
				TextBox description = Assert.IsType<TextBox>(view.FindControl<TextBox>("_descriptionBox"));
				Assert.False(send.IsEffectivelyEnabled);
				description.Text = "The update failed after I clicked Update.";
				Assert.True(send.IsEffectivelyEnabled);

				window.UpdateLayout();
				Point position = send.TranslatePoint(new Point(send.Bounds.Width / 2, send.Bounds.Height / 2), window)
					?? throw new InvalidOperationException("The Send button is not attached to the report window.");
				window.MouseDown(position, MouseButton.Left);
				window.MouseUp(position, MouseButton.Left);
				await (model.SendCommand.ExecutionTask ?? Task.CompletedTask);

				Assert.Equal(description.Text, sender.Report?.Description);
				Assert.Equal("test log.txt", sender.Report?.LogPath);
				Assert.Equal("test diagnostics", sender.Report?.Diagnostics);
				Assert.Equal("Report queued", model.SendLabel);
				Assert.False(model.CanEditDescription);
				Assert.False(send.IsEffectivelyEnabled);
				Assert.Contains("queued for Sentry with Log.txt", model.Status, StringComparison.Ordinal);
				Assert.Contains(Sender.ReportId, model.Status, StringComparison.Ordinal);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaFact]
		public void FirstLineContinuesAfter81CharactersWithoutLosingTextOrCaret()
		{
			const string firstLine = "kjhsdafkjjhsdfkhsdfkjhsdfkjshafkjhsdfkjhsdfkjhsdfkjhsdfkjhsdfkjhsdfkjhsdfkjhfdfdf";
			using BugReportViewModel model = CreateModel(new Sender());
			Window window = CreateWindow(model);
			window.Show();
			try
			{
				TextBox description = Assert.IsType<TextBox>(Assert.IsType<BugReportView>(window.Content).FindControl<TextBox>("_descriptionBox"));
				description.Focus();
				window.KeyTextInput(firstLine);
				Dispatcher.UIThread.RunJobs();
				Assert.Equal(firstLine, description.Text);
				foreach (char character in "more text")
				{
					window.KeyTextInput(character.ToString());
					Dispatcher.UIThread.RunJobs();
				}
				Assert.Equal(firstLine + "\nmore text", description.Text);
				Assert.Equal(description.Text, model.Description);
				Assert.Equal(Assert.IsType<string>(description.Text).Length, description.CaretIndex);
				window.KeyTextInput(" continues here");
				Dispatcher.UIThread.RunJobs();
				Assert.Equal(firstLine + "\nmore text continues here", description.Text);
				Assert.Equal(description.Text, model.Description);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData("")]
		[InlineData("\nExtra detail.")]
		[InlineData("\r\nExtra detail.")]
		public void EditingBeforeExistingTextKeepsTheOverflowTogether(string body)
		{
			string existing = "Another test bug" + body;
			const string prefix = "I used the Report bug feature and it said it queued. I would expect it to submit ";
			using BugReportViewModel model = CreateModel(new Sender());
			Window window = CreateWindow(model);
			window.Show();
			try
			{
				TextBox description = Assert.IsType<TextBox>(Assert.IsType<BugReportView>(window.Content).FindControl<TextBox>("_descriptionBox"));
				description.Focus();
				window.KeyTextInput(existing);
				description.CaretIndex = 0;
				foreach (char character in prefix)
				{
					window.KeyTextInput(character.ToString());
					Dispatcher.UIThread.RunJobs();
				}
				Assert.Equal(prefix + "\n" + existing, description.Text);
				Assert.Equal(description.Text, model.Description);
				Assert.Equal(prefix.Length + 1, description.CaretIndex);
				window.KeyTextInput("Added detail. ");
				Dispatcher.UIThread.RunJobs();
				Assert.Equal(prefix + "\nAdded detail. " + existing, description.Text);
				Assert.Equal(description.Text, model.Description);
				description.SelectionStart = 0;
				description.SelectionEnd = prefix.Length;
				description.SelectedText = String.Empty;
				Dispatcher.UIThread.RunJobs();
				Assert.Equal("Added detail. " + existing, description.Text);
				Assert.Equal(description.Text, model.Description);
				Assert.Equal(0, description.CaretIndex);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData("x")]
		[InlineData("\U0001F600")]
		public void BackspaceAtAutomaticWrapDeletesThePreviousCharacter(string character)
		{
			string firstLine = new string('x', 80) + character;
			using BugReportViewModel model = CreateModel(new Sender());
			Window window = CreateWindow(model);
			window.Show();
			try
			{
				TextBox description = Assert.IsType<TextBox>(Assert.IsType<BugReportView>(window.Content).FindControl<TextBox>("_descriptionBox"));
				description.Focus();
				window.KeyTextInput(firstLine + "Body");
				Dispatcher.UIThread.RunJobs();
				Assert.Equal(firstLine + "\nBody", description.Text);
				description.CaretIndex = firstLine.Length + 1;
				window.KeyPress(Key.Back, RawInputModifiers.None, PhysicalKey.Backspace, null);
				window.KeyRelease(Key.Back, RawInputModifiers.None, PhysicalKey.Backspace, null);
				Dispatcher.UIThread.RunJobs();
				Assert.Equal(new string('x', 80) + "B\nody", description.Text);
				Assert.Equal(description.Text, model.Description);
				Assert.Equal(80, description.CaretIndex);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData("\n")]
		[InlineData("\r\n")]
		public void BackspaceAtManualLineBreakJoinsTheLines(string newline)
		{
			using BugReportViewModel model = CreateModel(new Sender());
			Window window = CreateWindow(model);
			window.Show();
			try
			{
				TextBox description = Assert.IsType<TextBox>(Assert.IsType<BugReportView>(window.Content).FindControl<TextBox>("_descriptionBox"));
				description.Focus();
				window.KeyTextInput("Summary" + newline + "Body");
				description.CaretIndex = "Summary".Length + newline.Length;
				window.KeyPress(Key.Back, RawInputModifiers.None, PhysicalKey.Backspace, null);
				window.KeyRelease(Key.Back, RawInputModifiers.None, PhysicalKey.Backspace, null);
				Dispatcher.UIThread.RunJobs();
				Assert.Equal("SummaryBody", description.Text);
				Assert.Equal(description.Text, model.Description);
				Assert.Equal("Summary".Length, description.CaretIndex);
			}
			finally
			{
				window.Close();
			}
		}

		[AvaloniaTheory]
		[InlineData("\n")]
		[InlineData("\r\n")]
		public void MultilineInsertionPreservesTheBodyAndExistingLineBreaks(string newline)
		{
			string firstLine = new string('x', 81);
			string body = new string('b', 180) + newline + "Last line";
			using BugReportViewModel model = CreateModel(new Sender());
			Window window = CreateWindow(model);
			window.Show();
			try
			{
				TextBox description = Assert.IsType<TextBox>(Assert.IsType<BugReportView>(window.Content).FindControl<TextBox>("_descriptionBox"));
				description.Focus();
				window.KeyTextInput(firstLine + "overflow" + newline + body);
				Dispatcher.UIThread.RunJobs();
				Assert.Equal(firstLine + "\noverflow" + newline + body, description.Text);
				Assert.Equal(description.Text, model.Description);
				Assert.Equal(Assert.IsType<string>(description.Text).Length, description.CaretIndex);
			}
			finally
			{
				window.Close();
			}
		}

		[Fact]
		public async Task SubmissionFailurePreservesTheDraftAndAllowsAnEditedRetry()
		{
			Sender sender = new Sender { FailSubmissionOnce = true };
			using BugReportViewModel model = CreateModel(sender);
			model.Description = "The tool does not open.\nClick Run to reproduce.";

			await model.SendCommand.ExecuteAsync(null);
			BugReportRequest firstAttempt = Assert.IsType<BugReportRequest>(sender.Report);

			Assert.Equal(firstAttempt.Description, model.Description);
			Assert.True(model.CanEditDescription);
			Assert.Equal("Send report", model.SendLabel);
			Assert.Equal("The log could not be read.", model.Status);
			Assert.True(model.SendCommand.CanExecute(null));

			model.Description = "The update failed.\nCorrected details.";
			await model.SendCommand.ExecuteAsync(null);

			Assert.NotSame(firstAttempt, sender.Report);
			Assert.Equal(model.Description, sender.Report?.Description);
			Assert.Equal(2, sender.Calls);
			Assert.False(model.SendCommand.CanExecute(null));
			Assert.Equal("Report queued", model.SendLabel);
		}

		[AvaloniaFact]
		public void MessageLimitPreservesInputAndShowsAnAccessibleCorrection()
		{
			using BugReportViewModel model = CreateModel(new Sender());
			Window window = CreateWindow(model);
			window.Show();
			try
			{
				BugReportView view = Assert.IsType<BugReportView>(window.Content);
				TextBox description = Assert.IsType<TextBox>(view.FindControl<TextBox>("_descriptionBox"));
				TextBlock length = Assert.IsType<TextBlock>(view.FindControl<TextBlock>("_descriptionLengthText"));
				TextBlock error = Assert.IsType<TextBlock>(view.FindControl<TextBlock>("_descriptionErrorText"));
				Button send = Assert.IsType<Button>(view.FindControl<Button>("_sendButton"));

				description.Text = "Summary\n" + new string('x', 3678);
				Assert.False(length.IsVisible);
				description.Text += "x";
				Assert.True(length.IsVisible);
				Assert.Equal("3687 / 4096", length.Text);

				description.Text = "Summary\n" + new string('x', 4088);
				Assert.Equal("4096 / 4096", length.Text);
				Assert.False(error.IsVisible);
				Assert.True(send.IsEffectivelyEnabled);

				string tooLong = description.Text + "x";
				description.Text = tooLong;
				Assert.Equal(tooLong, description.Text);
				Assert.Equal(tooLong, model.Description);
				Assert.False(description.IsReadOnly);
				Assert.False(send.IsEffectivelyEnabled);
				Assert.True(error.IsVisible);
				Assert.Equal("Shorten your message to 4096 characters or fewer.", error.Text);
				Assert.Contains("report-length-error", length.Classes);

				description.Text = "Corrected report";
				Assert.False(length.IsVisible);
				Assert.False(error.IsVisible);
				Assert.True(send.IsEffectivelyEnabled);
			}
			finally
			{
				window.Close();
			}
		}

		[Theory]
		[InlineData("x")]
		[InlineData("\U0001F600")]
		public void MessageLimitCountsUnicodeCodePoints(string character)
		{
			using BugReportViewModel model = CreateModel(new Sender());
			model.Description = "Summary\n" + String.Concat(Enumerable.Repeat(character, 4088));
			Assert.Equal("4096 / 4096", model.DescriptionLengthText);
			Assert.True(model.SendCommand.CanExecute(null));
			Assert.Equal(model.Description, new BugReportRequest(model.Description, "test log.txt", "test diagnostics").Description);

			model.Description += character;
			Assert.Equal("4097 / 4096", model.DescriptionLengthText);
			Assert.False(model.SendCommand.CanExecute(null));
			Assert.Throws<ArgumentException>(() => new BugReportRequest(model.Description, "test log.txt", "test diagnostics"));
		}

		[Fact]
		public void MessageLimitIncludesTheInsertedFirstLineBreak()
		{
			using BugReportViewModel model = CreateModel(new Sender());
			model.Description = new string('x', 4096);
			Assert.Equal("4097 / 4096", model.DescriptionLengthText);
			Assert.False(model.SendCommand.CanExecute(null));
			Assert.Throws<ArgumentException>(() => new BugReportRequest(model.Description, "test log.txt", "test diagnostics"));
		}

		[Fact]
		public async Task ClosingTheReportCancelsPendingWorkAndKeepsTheDescription()
		{
			TaskCompletionSource started = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
			Sender sender = new Sender { WaitUntilCancelled = started };
			using BugReportViewModel model = CreateModel(sender);
			model.Description = "A report in progress";
			Task send = model.SendCommand.ExecuteAsync(null);
			await started.Task.WaitAsync(TimeSpan.FromSeconds(5));

			model.Dispose();
			await send.WaitAsync(TimeSpan.FromSeconds(5));

			Assert.Equal("A report in progress", model.Description);
			Assert.False(model.IsBusy);
			Assert.False(model.SendCommand.CanExecute(null));
			Assert.Contains("cancelled", model.Status, StringComparison.Ordinal);
		}

		static Window CreateWindow(BugReportViewModel model)
		{
			if (Application.Current is Application app && !app.Styles.OfType<FluentAvaloniaTheme>().Any())
			{
				app.Styles.Add(new FluentAvaloniaTheme { PreferSystemTheme = false, PreferUserAccentColor = false });
			}
			return new Window { Content = new BugReportView(model), Width = 820, Height = 800 };
		}

		static BugReportViewModel CreateModel(Sender sender) => new BugReportViewModel(sender, new Host(), "test log.txt", "test diagnostics", NullLogger<BugReportViewModel>.Instance);

		sealed class Sender : IBugReportSender
		{
			public const string ReportId = "0123456789abcdef0123456789abcdef";
			public string Destination => "Sentry: Unreal Toolbox";
			public BugReportRequest? Report { get; private set; }
			public int Calls { get; private set; }
			public bool FailSubmissionOnce { get; init; }
			public TaskCompletionSource? WaitUntilCancelled { get; init; }

			public async Task<string> SendAsync(BugReportRequest report, CancellationToken cancellationToken)
			{
				Calls++;
				Report = report;
				if (WaitUntilCancelled != null)
				{
					WaitUntilCancelled.SetResult();
					await Task.Delay(Timeout.InfiniteTimeSpan, cancellationToken);
				}
				if (FailSubmissionOnce && Calls == 1)
				{
					throw new InvalidOperationException("The log could not be read.");
				}
				return ReportId;
			}
		}

		sealed class Host : IToolboxPluginHost
		{
			public Control? Content { get; private set; }
			public string? Title { get; private set; }
			public int Shown { get; private set; }
			public HostWindow Window { get; } = new HostWindow();
			public void UpdateStatus() { }
			public void OpenToolboxPage(ToolboxPage page) { }
			public void OpenToolsForUgs() { }
			public void OpenPluginSettings(Type pluginType) { }
			public void RevealInFileBrowser(string path) { }
			public void ExitApplication() { }
			public IToolboxWindow ShowWindow(Control content, string title)
			{
				Content = content;
				Title = title;
				Shown++;
				return Window;
			}
		}

		sealed class HostWindow : IToolboxWindow
		{
			public int Activations { get; private set; }
			public event Action? Closed;
			public void Activate() => Activations++;
			public void Close() => Closed?.Invoke();
		}
	}
}
