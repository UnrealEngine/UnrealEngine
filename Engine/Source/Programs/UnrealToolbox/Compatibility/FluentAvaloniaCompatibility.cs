// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Specialized;
using Avalonia;
using Avalonia.Collections;
using Avalonia.Controls;
using Avalonia.Controls.Primitives;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Themes.Fluent;

#pragma warning disable CA1501

namespace FluentAvalonia.Styling
{
	class FluentAvaloniaTheme : FluentTheme
	{
		public bool PreferSystemTheme { get; set; }
		public bool PreferUserAccentColor { get; set; }
	}
}

namespace FluentAvalonia.UI.Controls
{
	enum FASymbol
	{
		Code,
		Document,
		Download,
		Filter,
		Globe,
		Help,
		Home,
		Important,
		Library,
		People,
		Play,
		Settings,
		Shop,
		Sync,
	}

	class FAIconSource
	{
		public virtual Control CreateIcon()
			=> new TextBlock();
	}

	class FASymbolIconSource : FAIconSource
	{
		public FASymbol Symbol { get; set; }

		public override Control CreateIcon()
			=> new FASymbolIcon { Symbol = Symbol };
	}

	class FASymbolIcon : TextBlock
	{
		public static readonly StyledProperty<FASymbol> SymbolProperty =
			AvaloniaProperty.Register<FASymbolIcon, FASymbol>(nameof(Symbol));

		static FASymbolIcon()
		{
			SymbolProperty.Changed.AddClassHandler<FASymbolIcon>((icon, _) => icon.UpdateText());
		}

		public FASymbol Symbol
		{
			get => GetValue(SymbolProperty);
			set => SetValue(SymbolProperty, value);
		}

		public FASymbolIcon()
		{
			FontFamily = new FontFamily("Segoe Fluent Icons, Segoe MDL2 Assets");
			HorizontalAlignment = HorizontalAlignment.Center;
			VerticalAlignment = VerticalAlignment.Center;
			TextAlignment = TextAlignment.Center;
			UpdateText();
		}

		void UpdateText()
		{
			Text = Symbol switch
			{
				FASymbol.Code => "\uE943",
				FASymbol.Document => "\uE8A5",
				FASymbol.Download => "\uE896",
				FASymbol.Filter => "\uE71C",
				FASymbol.Globe => "\uE774",
				FASymbol.Help => "\uE897",
				FASymbol.Home => "\uE80F",
				FASymbol.Important => "\uE783",
				FASymbol.Library => "\uE8F1",
				FASymbol.People => "\uE716",
				FASymbol.Play => "\uE768",
				FASymbol.Settings => "\uE713",
				FASymbol.Shop => "\uE719",
				FASymbol.Sync => "\uE895",
				_ => String.Empty,
			};
		}
	}

	class FAProgressRing : ProgressBar
	{
		public FAProgressRing()
		{
			IsIndeterminate = true;
			Minimum = 0;
			Maximum = 100;
		}
	}

	enum FAContentDialogResult
	{
		None,
		Primary,
	}

	class FAContentDialog : Window
	{
		FAContentDialogResult _result = FAContentDialogResult.None;

		public string? PrimaryButtonText { get; set; }
		public string? CloseButtonText { get; set; }

		public async Task<FAContentDialogResult> ShowAsync(Window? owner)
		{
			object? dialogContent = Content;
			Width = 420;
			SizeToContent = SizeToContent.Height;
			CanResize = false;
			WindowStartupLocation = WindowStartupLocation.CenterOwner;
			Content = CreateDialogContent(dialogContent);

			if (owner != null)
			{
				return await ShowDialog<FAContentDialogResult>(owner);
			}

			TaskCompletionSource<FAContentDialogResult> completion = new TaskCompletionSource<FAContentDialogResult>();
			Closed += (_, _) => completion.TrySetResult(_result);
			Show();
			return await completion.Task;
		}

		public new void Hide()
		{
			Close(_result);
		}

		Control CreateDialogContent(object? dialogContent)
		{
			StackPanel panel = new StackPanel
			{
				Margin = new Thickness(20),
				Spacing = 16,
			};

			if (!String.IsNullOrEmpty(Title))
			{
				panel.Children.Add(new TextBlock
				{
					Text = Title,
					FontSize = 18,
					FontWeight = FontWeight.SemiBold,
					TextWrapping = TextWrapping.Wrap,
				});
			}

			panel.Children.Add(dialogContent as Control ?? new TextBlock
			{
				Text = dialogContent?.ToString() ?? String.Empty,
				TextWrapping = TextWrapping.Wrap,
			});

			StackPanel buttons = new StackPanel
			{
				Orientation = Orientation.Horizontal,
				HorizontalAlignment = HorizontalAlignment.Right,
				Spacing = 8,
			};

			if (!String.IsNullOrEmpty(CloseButtonText))
			{
				Button closeButton = new Button { Content = CloseButtonText };
				closeButton.Click += (_, _) =>
				{
					_result = FAContentDialogResult.None;
					Close(_result);
				};
				buttons.Children.Add(closeButton);
			}

			if (!String.IsNullOrEmpty(PrimaryButtonText))
			{
				Button primaryButton = new Button { Content = PrimaryButtonText };
				primaryButton.Click += (_, _) =>
				{
					_result = FAContentDialogResult.Primary;
					Close(_result);
				};
				buttons.Children.Add(primaryButton);
			}

			if (buttons.Children.Count > 0)
			{
				panel.Children.Add(buttons);
			}

			return panel;
		}
	}

	class FANavigationViewSelectionChangedEventArgs : EventArgs
	{
		public object? SelectedItem { get; }

		public FANavigationViewSelectionChangedEventArgs(object? selectedItem)
		{
			SelectedItem = selectedItem;
		}
	}

	class FANavigationViewItem : ContentControl
	{
		public FAIconSource? IconSource { get; set; }
		public new object? Tag { get; set; }
	}

	class FANavigationView : UserControl
	{
		readonly Border _paneBorder;
		readonly DockPanel _navigationPanel;
		readonly TextBlock _paneTitleBlock;
		readonly StackPanel _menuPanel;
		readonly StackPanel _footerPanel;
		readonly ContentControl _contentHost;
		double _openPaneLength = 260.0;
		bool _isSettingsVisible;
		string? _paneDisplayMode;
		string? _paneTitle;
		IBrush? _borderBrush;
		object? _selectedItem;

		public AvaloniaList<object> MenuItems { get; } = new AvaloniaList<object>();
		public AvaloniaList<object> FooterMenuItems { get; } = new AvaloniaList<object>();

		public event EventHandler<FANavigationViewSelectionChangedEventArgs>? SelectionChanged;

		public double OpenPaneLength
		{
			get => _openPaneLength;
			set
			{
				_openPaneLength = value;
				_navigationPanel.Width = value;
				_paneBorder.Width = value;
			}
		}

		public bool IsSettingsVisible
		{
			get => _isSettingsVisible;
			set => _isSettingsVisible = value;
		}

		public string? PaneDisplayMode
		{
			get => _paneDisplayMode;
			set => _paneDisplayMode = value;
		}

		public string? PaneTitle
		{
			get => _paneTitle;
			set
			{
				_paneTitle = value;
				_paneTitleBlock.Text = value ?? String.Empty;
				_paneTitleBlock.IsVisible = !String.IsNullOrEmpty(value);
			}
		}

		public new IBrush? BorderBrush
		{
			get => _borderBrush;
			set
			{
				_borderBrush = value;
				_paneBorder.BorderBrush = value;
			}
		}

		public object? SelectedItem
		{
			get => _selectedItem;
			set
			{
				if (!Object.ReferenceEquals(_selectedItem, value))
				{
					_selectedItem = value;
					UpdateSelection();
					SelectionChanged?.Invoke(this, new FANavigationViewSelectionChangedEventArgs(value));
				}
			}
		}

		public new object? Content
		{
			get => _contentHost.Content;
			set => _contentHost.Content = value;
		}

		public FANavigationView()
		{
			MenuItems.CollectionChanged += OnItemsChanged;
			FooterMenuItems.CollectionChanged += OnItemsChanged;

			_paneTitleBlock = new TextBlock
			{
				FontSize = 14,
				FontWeight = FontWeight.SemiBold,
				IsVisible = false,
				Margin = new Thickness(8, 0, 8, 10),
			};
			_menuPanel = new StackPanel { Spacing = 2 };
			_footerPanel = new StackPanel { Spacing = 2 };
			_contentHost = new ContentControl();

			_navigationPanel = new DockPanel
			{
				Width = _openPaneLength,
				LastChildFill = true,
			};
			DockPanel.SetDock(_paneTitleBlock, Dock.Top);
			DockPanel.SetDock(_footerPanel, Dock.Bottom);
			_navigationPanel.Children.Add(_paneTitleBlock);
			_navigationPanel.Children.Add(_footerPanel);
			_navigationPanel.Children.Add(_menuPanel);

			Grid root = new Grid
			{
				ColumnDefinitions =
				{
					new ColumnDefinition(GridLength.Auto),
					new ColumnDefinition(GridLength.Star),
				}
			};
			_paneBorder = new Border
			{
				Width = _openPaneLength,
				BorderBrush = _borderBrush,
				BorderThickness = new Thickness(0, 0, 1, 0),
				Padding = new Thickness(8),
				Child = _navigationPanel,
			};
			root.Children.Add(_paneBorder);
			Grid.SetColumn(_contentHost, 1);
			root.Children.Add(_contentHost);

			base.Content = root;
		}

		void OnItemsChanged(object? sender, NotifyCollectionChangedEventArgs e)
		{
			RebuildItems();
		}

		void RebuildItems()
		{
			_menuPanel.Children.Clear();
			foreach (object item in MenuItems)
			{
				_menuPanel.Children.Add(CreateButton(item));
			}

			_footerPanel.Children.Clear();
			foreach (object item in FooterMenuItems)
			{
				_footerPanel.Children.Add(CreateButton(item));
			}

			UpdateSelection();
		}

		Button CreateButton(object item)
		{
			Button button = new Button
			{
				HorizontalAlignment = HorizontalAlignment.Stretch,
				HorizontalContentAlignment = HorizontalAlignment.Stretch,
				Content = CreateButtonContent(item),
				Tag = item,
			};
			button.Click += (_, _) => SelectedItem = item;
			return button;
		}

		static Control CreateButtonContent(object item)
		{
			if (item is FANavigationViewItem navigationItem)
			{
				StackPanel panel = new StackPanel
				{
					Orientation = Orientation.Horizontal,
					Spacing = 8,
				};
				if (navigationItem.IconSource != null)
				{
					Control icon = navigationItem.IconSource.CreateIcon();
					icon.Width = 20;
					panel.Children.Add(icon);
				}
				panel.Children.Add(new TextBlock
				{
					Text = navigationItem.Content?.ToString() ?? String.Empty,
					VerticalAlignment = VerticalAlignment.Center,
				});
				return panel;
			}

			return new TextBlock { Text = item.ToString() ?? String.Empty };
		}

		void UpdateSelection()
		{
			UpdateSelection(_menuPanel);
			UpdateSelection(_footerPanel);
		}

		void UpdateSelection(StackPanel panel)
		{
			foreach (Control child in panel.Children)
			{
				if (child is Button button)
				{
					button.Classes.Set("accent", Object.ReferenceEquals(button.Tag, _selectedItem));
				}
			}
		}
	}
}

#pragma warning restore CA1501
