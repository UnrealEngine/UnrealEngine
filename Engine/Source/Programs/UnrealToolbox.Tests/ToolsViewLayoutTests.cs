// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Controls.Templates;
using Avalonia.Headless.XUnit;
using Avalonia.Layout;
using Avalonia.LogicalTree;
using Avalonia.Styling;
using Avalonia.VisualTree;
using EpicGames.Horde;
using EpicGames.Horde.Tools;
using FluentAvalonia.Styling;
using Xunit;

namespace UnrealToolbox.Tests
{
	public class ToolsViewLayoutTests
	{
		[AvaloniaFact]
		public void ToolExtensionListReservesScrollbarClearance()
		{
			using ToolsView toolsView = new ToolsView();
			ItemsControl toolList = Assert.IsType<ItemsControl>(toolsView.FindControl<ItemsControl>("_toolList"));

			Style itemStyle = toolsView.Styles
				.OfType<Style>()
				.Single(x => x.Selector?.ToString() == "ListBox.ToolExtensionList ListBoxItem");
			Setter marginSetter = itemStyle.Setters
				.OfType<Setter>()
				.Single(x => x.Property == Layoutable.MarginProperty);

			Thickness toolListMargin = toolList.Margin;
			Thickness extensionListMargin = Assert.IsType<Thickness>(marginSetter.Value);

			Assert.Equal(16, toolListMargin.Right);
			Assert.Equal(toolListMargin.Right, extensionListMargin.Right);
		}

		[AvaloniaFact]
		public void ToolExtensionActionTemplatesEvaluateAccessibleActionName()
		{
			using ToolsView toolsView = new ToolsView();
			using ToolExtensionItemViewModel retryAction = new ToolExtensionItemViewModel(CreateTemplateExtension(), NullToolExtensionManager.Instance);
			retryAction.ActionText = "Retry";
			List<Control> extensionTemplateRoots = toolsView.GetLogicalDescendants()
				.OfType<ItemsControl>()
				.Select(control => control.ItemTemplate)
				.OfType<IDataTemplate>()
				.Select(template => template.Build(null))
				.OfType<Control>()
				.ToList();

			foreach (Control templateRoot in extensionTemplateRoots)
			{
				templateRoot.DataContext = retryAction;
			}

			List<Button> extensionActionButtons = extensionTemplateRoots
				.SelectMany(control => control.GetLogicalDescendants().OfType<Button>())
				.Where(button => button.Classes.Contains("ExtensionTextAction"))
				.ToList();

			Assert.Equal(2, extensionActionButtons.Count);
			Assert.All(extensionActionButtons, button => Assert.Equal("Retry", AutomationProperties.GetName(button)));
		}

		[AvaloniaFact]
		public void ToolExtensionActionTemplatesShowUninstallButtonsForInstalledExtensions()
		{
			using ToolsView toolsView = new ToolsView();
			using ToolExtensionItemViewModel installedExtension = new ToolExtensionItemViewModel(CreateTemplateExtension(), new UninstallableToolExtensionManager());
			installedExtension.MatchesInstalledFilter = true;
			List<Control> extensionTemplateRoots = toolsView.GetLogicalDescendants()
				.OfType<ItemsControl>()
				.Select(control => control.ItemTemplate)
				.OfType<IDataTemplate>()
				.Select(template => template.Build(null))
				.OfType<Control>()
				.ToList();

			foreach (Control templateRoot in extensionTemplateRoots)
			{
				templateRoot.DataContext = installedExtension;
			}

			List<Button> uninstallButtons = extensionTemplateRoots
				.SelectMany(control => control.GetLogicalDescendants().OfType<Button>())
				.Where(button => button.Classes.Contains("UninstallActionButton"))
				.ToList();

			Assert.Equal(2, uninstallButtons.Count);
			Assert.All(uninstallButtons, button =>
			{
				Assert.True(button.IsVisible);
				Assert.Equal("Uninstall extension", AutomationProperties.GetName(button));
				Assert.NotNull(button.Command);
			});
		}

		[AvaloniaFact]
		public void ToolExtensionActionTemplatesHideUninstallButtonsWhenPrimaryActionIsShown()
		{
			using ToolsView toolsView = new ToolsView();
			using ToolExtensionItemViewModel updatingExtension = new ToolExtensionItemViewModel(CreateTemplateExtension(), new UninstallableToolExtensionManager());
			updatingExtension.MatchesInstalledFilter = true;
			updatingExtension.ActionText = "Update";
			updatingExtension.ShowAction = true;
			List<Control> extensionTemplateRoots = toolsView.GetLogicalDescendants()
				.OfType<ItemsControl>()
				.Select(control => control.ItemTemplate)
				.OfType<IDataTemplate>()
				.Select(template => template.Build(null))
				.OfType<Control>()
				.ToList();

			foreach (Control templateRoot in extensionTemplateRoots)
			{
				templateRoot.DataContext = updatingExtension;
			}

			List<Button> uninstallButtons = extensionTemplateRoots
				.SelectMany(control => control.GetLogicalDescendants().OfType<Button>())
				.Where(button => button.Classes.Contains("UninstallActionButton"))
				.ToList();

			Assert.Equal(2, uninstallButtons.Count);
			Assert.All(uninstallButtons, button => Assert.False(button.IsVisible));
		}


		[AvaloniaFact]
		public void ToolAndExtensionListCardsHaveMatchingVerticalSpacing()
		{
			using ToolsWindowItemViewModel firstTool = CreateToolItem("layout-tool-one");
			using ToolsWindowItemViewModel secondTool = CreateToolItem("layout-tool-two");
			using ToolsView toolView = new ToolsView();
			ToolsWindowViewModel toolViewModel = new ToolsWindowViewModel();
			toolView.DataContext = toolViewModel;
			toolViewModel.FilteredItems.Add(firstTool);
			toolViewModel.FilteredItems.Add(secondTool);

			using ToolExtensionItemViewModel firstExtension = CreateExtensionItem("layout-extension-one", "Short extension description.");
			using ToolExtensionItemViewModel secondExtension = CreateExtensionItem("layout-extension-two", "Another short extension description.");
			using ToolsView extensionView = new ToolsView();
			ToolsWindowViewModel extensionViewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			extensionView.DataContext = extensionViewModel;
			extensionViewModel.FilteredToolExtensions.Add(firstExtension);
			extensionViewModel.FilteredToolExtensions.Add(secondExtension);

			Window? toolWindow = null;
			Window? extensionWindow = null;
			try
			{
				toolWindow = ShowWindow(toolView);
				extensionWindow = ShowWindow(extensionView);

				double toolSpacing = GetVerticalSpacing(toolView);
				double extensionSpacing = GetVerticalSpacing(extensionView);
				double toolStride = GetVerticalStride(toolView);
				double extensionStride = GetVerticalStride(extensionView);

				Assert.True(Math.Abs(toolSpacing - extensionSpacing) < 0.01,
					$"Tool cards are {toolSpacing} pixels apart, but extension cards are {extensionSpacing} pixels apart.");
				Assert.True(Math.Abs(toolStride - extensionStride) < 0.01,
					$"Tool cards have a {toolStride}-pixel vertical stride, but extension cards have a {extensionStride}-pixel stride.");
			}
			finally
			{
				extensionWindow?.Close();
				toolWindow?.Close();
				extensionViewModel.Dispose();
				toolViewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolExtensionListCardsReserveTwoDescriptionLines()
		{
			const string shortDescriptionText = "Short extension description.";
			const string longDescriptionText = "This extension description is deliberately long enough to occupy more than one visual line in the constrained list card text column while still being trimmed after the second line.";
			using ToolExtensionItemViewModel shortDescription = CreateExtensionItem("layout-extension-short", shortDescriptionText);
			using ToolExtensionItemViewModel longDescription = CreateExtensionItem("layout-extension-long", longDescriptionText);
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			toolsView.DataContext = viewModel;
			viewModel.FilteredToolExtensions.Add(shortDescription);
			viewModel.FilteredToolExtensions.Add(longDescription);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				List<Border> cards = GetVisibleToolCards(toolsView);

				Assert.Equal(2, cards.Count);
				TextBlock shortDescriptionSlot = cards.SelectMany(card => card.GetVisualDescendants().OfType<TextBlock>())
					.Single(textBlock => textBlock.Text == shortDescriptionText);
				TextBlock longDescriptionSlot = cards.SelectMany(card => card.GetVisualDescendants().OfType<TextBlock>())
					.Single(textBlock => textBlock.Text == longDescriptionText);

				Assert.Equal(cards[0].Bounds.Height, cards[1].Bounds.Height, 2);
				Assert.Equal(28, shortDescriptionSlot.Bounds.Height, 2);
				Assert.Equal(28, longDescriptionSlot.Bounds.Height, 2);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolExtensionListDoesNotShowPolicyOrManagementLabels()
		{
			using ToolExtensionItemViewModel extension = CreateExtensionItem("layout-extension-labels", "Extension label visibility.", management: "install");
			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			toolsView.DataContext = viewModel;
			viewModel.FilteredToolExtensions.Add(extension);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				Border card = Assert.Single(GetVisibleToolCards(toolsView));

				Assert.DoesNotContain(card.GetVisualDescendants().OfType<TextBlock>(), textBlock => textBlock.Text == extension.PolicyText);
				Assert.DoesNotContain(card.GetVisualDescendants().OfType<TextBlock>(), textBlock => textBlock.Text == extension.ManagementText);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		[AvaloniaFact]
		public void ToolExtensionListAlignsHostLogosAndStatusBadges()
		{
			ClaudeHostToolExtensionManager manager = new ClaudeHostToolExtensionManager();
			using ToolExtensionItemViewModel readyToInstall = new ToolExtensionItemViewModel(
				CreateTemplateExtension("layout-extension-ready", "Short description.", management: "guide", displayName: "A deliberately wide extension title for layout testing"),
				manager);
			using ToolExtensionItemViewModel installed = new ToolExtensionItemViewModel(
				CreateTemplateExtension("layout-extension-installed", "Another short description.", management: "guide", displayName: "Short extension"),
				manager);
			readyToInstall.StatusText = "Ready to install";
			installed.StatusText = "Installed";
			installed.ActionText = String.Empty;
			installed.ShowAction = false;
			installed.MatchesInstalledFilter = true;

			using ToolsView toolsView = new ToolsView();
			ToolsWindowViewModel viewModel = new ToolsWindowViewModel
			{
				ShowToolExtensions = true,
			};
			toolsView.DataContext = viewModel;
			viewModel.FilteredToolExtensions.Add(readyToInstall);
			viewModel.FilteredToolExtensions.Add(installed);

			Window? window = null;
			try
			{
				window = ShowWindow(toolsView);
				List<Border> cards = GetVisibleToolCards(toolsView);
				Assert.Equal(2, cards.Count);
				List<Border> hostLogos = cards
					.Select(card => card.GetVisualDescendants().OfType<Border>()
						.Single(border => border.IsVisible && border.Width == 22 && border.Height == 22))
					.ToList();
				List<TextBlock> statusBadges = new List<TextBlock>
				{
					cards[0].GetVisualDescendants().OfType<TextBlock>().Single(textBlock => textBlock.Text == readyToInstall.StatusText),
					cards[1].GetVisualDescendants().OfType<TextBlock>().Single(textBlock => textBlock.Text == installed.StatusText),
				};

				Assert.Equal(GetHorizontalRight(hostLogos[0], toolsView), GetHorizontalRight(hostLogos[1], toolsView), 2);
				Assert.Equal(GetHorizontalRight(statusBadges[0], toolsView), GetHorizontalRight(statusBadges[1], toolsView), 2);
			}
			finally
			{
				window?.Close();
				viewModel.Dispose();
			}
		}

		static ToolsWindowItemViewModel CreateToolItem(string id)
		{
			LayoutToolCatalogItem item = new LayoutToolCatalogItem
			{
				Id = new ToolId(id),
				Name = "Layout tool",
				Description = "Tool card description.",
			};
			return new ToolsWindowItemViewModel(item, new LayoutToolCatalog());
		}

		static ToolExtensionItemViewModel CreateExtensionItem(string id, string description, string policy = "optional", string management = "guide")
			=> new ToolExtensionItemViewModel(CreateTemplateExtension(id, description, policy, management), NullToolExtensionManager.Instance);

		static Window ShowWindow(Control content)
		{
			Window window = new Window
			{
				Width = 900,
				Height = 500,
			};
			window.Styles.Add(new FluentAvaloniaTheme());
			window.Content = content;
			window.Show();
			window.UpdateLayout();
			return window;
		}

		static double GetVerticalSpacing(Control view)
		{
			List<Border> cards = GetVisibleToolCards(view);
			Assert.Equal(2, cards.Count);

			double firstBottom = GetVerticalOffset(cards[0], view) + cards[0].Bounds.Height;
			double secondTop = GetVerticalOffset(cards[1], view);
			return secondTop - firstBottom;
		}

		static double GetVerticalStride(Control view)
		{
			List<Border> cards = GetVisibleToolCards(view);
			Assert.Equal(2, cards.Count);

			return GetVerticalOffset(cards[1], view) - GetVerticalOffset(cards[0], view);
		}

		static List<Border> GetVisibleToolCards(Control view)
		{
			return view.GetVisualDescendants()
				.OfType<Border>()
				.Where(border => border.Classes.Contains("ToolCard") && border.IsVisible && border.Bounds.Height > 0)
				.OrderBy(border => GetVerticalOffset(border, view))
				.ToList();
		}

		static double GetVerticalOffset(Control control, Control root)
		{
			Point? offset = control.TranslatePoint(default, root);
			Assert.True(offset.HasValue, "The card must be attached to the rendered list before measuring it.");
			return offset.GetValueOrDefault().Y;
		}

		static double GetHorizontalRight(Control control, Control root)
		{
			Point? offset = control.TranslatePoint(default, root);
			Assert.True(offset.HasValue, "The control must be attached to the rendered list before measuring it.");
			return offset.GetValueOrDefault().X + control.Bounds.Width;
		}

		sealed class LayoutToolCatalogItem : IToolCatalogItem
		{
			public ToolId Id { get; init; } = new ToolId("layout-tool");
			public string Name { get; init; } = String.Empty;
			public string Description { get; init; } = String.Empty;
			public ToolDeploymentInfo? Latest { get; init; }
			public bool IsInstallReady { get; init; } = true;
			public CurrentToolDeploymentInfo? Current { get; init; }
			public PendingToolDeploymentInfo? Pending { get; init; }
			public ToolSourceInfo? Source { get; init; }
			public IReadOnlyList<string> DependencyNames { get; } = Array.Empty<string>();
			public IReadOnlyList<string> RequiredByNames { get; } = Array.Empty<string>();
			public IReadOnlyList<ToolExtensionInfo> ToolExtensions { get; } = Array.Empty<ToolExtensionInfo>();
			public bool IsPinned { get; init; }
			public int PinOrder { get; init; }
			public event Action? OnItemChanged
			{
				add { }
				remove { }
			}

			public void Cancel() { }
			public void Install() { }
			public void Uninstall() { }
			public void Run() { }
			public void OpenDirectory() { }
		}

		sealed class LayoutToolCatalog : IToolCatalog
		{
			public bool AutoUpdate { get; set; }
			public Task InitialRefreshCompletedTask { get; } = Task.CompletedTask;
			public IReadOnlyList<IToolCatalogItem> Items { get; } = Array.Empty<IToolCatalogItem>();
			public event Action? OnItemsChanged
			{
				add { }
				remove { }
			}

			public void RequestUpdate() { }
			public void SetPinned(ToolId id, bool pinned) { }
		}

		sealed class UninstallableToolExtensionManager : IToolExtensionManager
		{
			public bool CanInstall(ToolExtensionInfo extension) => false;
			public bool CanUninstall(ToolExtensionInfo extension) => true;
			public bool CanInstallHost(ToolExtensionInfo extension) => false;
			public ToolExtensionHostInfo? GetHostInfo(ToolExtensionInfo extension) => null;
			public Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(ToolExtensionState.Installed);
			public void InvalidateStateCache() { }
			public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(false, "Install should not be called."));
			public Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(true, String.Empty));
			public Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(false, "Host setup should not be called."));
		}

		sealed class ClaudeHostToolExtensionManager : IToolExtensionManager
		{
			readonly ToolExtensionHostInfo _hostInfo = new ToolExtensionHostInfo
			{
				Host = "claude",
				DisplayName = "Claude Plugin",
				Icon = new ToolExtensionHostIconDeploySettings
				{
					Type = "file",
					FileName = "Resources/UnrealEngineLogo.png",
				},
			};

			public bool CanInstall(ToolExtensionInfo extension) => true;
			public bool CanUninstall(ToolExtensionInfo extension) => true;
			public bool CanInstallHost(ToolExtensionInfo extension) => false;
			public ToolExtensionHostInfo? GetHostInfo(ToolExtensionInfo extension) => _hostInfo;
			public Task<ToolExtensionState> GetStateAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(ToolExtensionState.NotInstalled);
			public void InvalidateStateCache() { }
			public Task<ToolExtensionInstallResult> InstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(true, String.Empty));
			public Task<ToolExtensionInstallResult> UninstallAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(true, String.Empty));
			public Task<ToolExtensionInstallResult> InstallHostAsync(ToolExtensionInfo extension, CancellationToken cancellationToken) => Task.FromResult(new ToolExtensionInstallResult(false, "Host setup should not be called."));
		}

		static ToolExtensionInfo CreateTemplateExtension(string id = "template-accessibility", string? description = null, string policy = "optional", string management = "guide", string? displayName = null)
		{
			string resolvedDisplayName = displayName ?? "Template accessibility";
			return new ToolExtensionInfo
			{
				ToolId = new ToolId(id),
				ToolName = resolvedDisplayName,
				SourceName = "template-tests",
				Host = "template-host",
				Kind = "pluginPackage",
				Id = id,
				DisplayName = resolvedDisplayName,
				Description = description,
				Policy = policy,
				Management = management,
				Version = "1.0",
				Parameters = new Dictionary<string, string>(),
			};
		}

	}
}
