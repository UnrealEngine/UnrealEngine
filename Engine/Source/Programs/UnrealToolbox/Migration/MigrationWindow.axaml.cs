// Copyright Epic Games, Inc. All Rights Reserved.

using Avalonia.Controls;
using Microsoft.Extensions.DependencyInjection;

namespace UnrealToolbox
{
	partial class MigrationWindow : Window, IDisposable
	{
		readonly MigrationWindowViewModel? _viewModel;

		public MigrationWindow()
			: this(null!, null!)
		{ }

		public MigrationWindow(IServiceProvider serviceProvider, IReadOnlyList<ToolMigrationEntry> entries)
		{
			InitializeComponent();

			if (serviceProvider != null)
			{
				IToolCatalog catalog = serviceProvider.GetRequiredService<IToolCatalog>();
				_viewModel = new MigrationWindowViewModel(catalog, entries);
				DataContext = _viewModel;
			}
		}

		public void Dispose()
		{
			_viewModel?.Dispose();
		}
	}
}
