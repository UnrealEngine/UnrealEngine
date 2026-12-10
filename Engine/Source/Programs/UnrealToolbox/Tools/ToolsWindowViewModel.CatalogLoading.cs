// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Avalonia.Threading;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox
{
	partial class ToolsWindowViewModel
	{
		bool _isSigningIn;
		string? _signInError;

		ToolCatalogRefreshState? CatalogRefreshState => (_catalog as IToolCatalogRefreshState)?.RefreshState;
		IReadOnlyList<ToolSourceSignIn> RequiredSignIns => CatalogRefreshState is { Result: ToolCatalogRefreshResult.AuthenticationRequired, SignInRequired: { } signIns }
			? signIns : Array.Empty<ToolSourceSignIn>();
		string RequiredSignInNames => String.Join(" and ", RequiredSignIns.Select(signIn => signIn.Name));

		public bool ShowSignIn => ShowCatalogStatus && RequiredSignIns.Count > 0;
		public bool CanSignIn => !_isSigningIn;
		public string SignInLabel => _isSigningIn ? "Signing in..." : RequiredSignIns.Count == 1 ? $"Sign in to {RequiredSignIns[0].Name}" : "Sign in";
		bool IsToolCatalogRefreshing => CatalogRefreshState is ToolCatalogRefreshState state
			? state.IsRefreshing || (state.Result == null && !state.IsCancelled && !_hasCompletedInitialRefresh)
			: _catalog != null && (IsRefreshing || !_hasCompletedInitialRefresh);

		public bool IsCatalogRefreshing => IsToolCatalogRefreshing || IsMetadataRefreshing;
		public bool IsCatalogLoading => ShowToolList && IsCatalogRefreshing && (_catalog?.Items.Count ?? 0) == 0 && FilteredItems.Count == 0;
		public bool ShowCatalogStatus => !IsCatalogRefreshing && (CatalogRefreshState?.IsCancelled == true
			|| CatalogRefreshState?.Result is ToolCatalogRefreshResult.AuthenticationRequired or ToolCatalogRefreshResult.Failed or ToolCatalogRefreshResult.Unavailable
			|| !String.IsNullOrWhiteSpace(_catalog?.RefreshError));

		public string CatalogStatusTitle => CatalogRefreshState?.IsCancelled == true ? "Catalog refresh cancelled"
			: CatalogRefreshState?.Result switch
			{
				ToolCatalogRefreshResult.AuthenticationRequired => RequiredSignIns.Count > 0 ? $"Sign in to {RequiredSignInNames}" : "Sign in to load tools",
				ToolCatalogRefreshResult.Unavailable => "Connect a marketplace",
				_ => "Some sources could not be refreshed",
			};

		public string CatalogStatusMessage => !String.IsNullOrWhiteSpace(_catalog?.RefreshError) ? _catalog.RefreshError
			: CatalogRefreshState?.IsCancelled == true ? "Refresh the catalog to try again."
			: ShowSignIn && _signInError != null ? _signInError
			: CatalogRefreshState?.Result switch
			{
				ToolCatalogRefreshResult.AuthenticationRequired => RequiredSignIns.Count > 0
					? $"Tools from {RequiredSignInNames} appear here after you sign in."
					: "Open Settings and sign in to the tool source. Then refresh the catalog.",
				ToolCatalogRefreshResult.Unavailable => "Open Settings to connect a tool marketplace.",
				_ => (_catalog?.Items.Count ?? 0) > 0
					? "Your existing tools are available. Refresh the catalog to try again."
					: "Check the tool source connection in Settings. Then refresh the catalog.",
			};

		public string CatalogEmptyTitle => HasSearchText || HasActiveFilters ? "No tools match." : "No tools yet.";
		public string CatalogEmptyMessage => HasSearchText || HasActiveFilters ? "Try another search or clear your filters."
			: AdditionalItems.Count > 0 ? AdditionalItemsHint
			: CatalogRefreshState?.Result == ToolCatalogRefreshResult.Success ? "Your connected sources returned no tools."
			: "Connect a tool marketplace in Settings.";

		/// <summary>
		/// Signs in to each source that asked for it. Each source refreshes the catalog afterwards, which clears the prompt.
		/// </summary>
		public async Task SignInAsync()
		{
			if (_isSigningIn)
			{
				return;
			}
			SetSigningIn(true, null);
			string? error = null;
			try
			{
				foreach (ToolSourceSignIn signIn in RequiredSignIns.ToArray())
				{
					await signIn.SignInAsync(CancellationToken.None);
				}
			}
			catch (OperationCanceledException)
			{
				error = "Sign-in was cancelled. Try again.";
			}
			catch (Exception ex)
			{
				_logger?.LogWarning(ex, "Unable to sign in to {Sources}", RequiredSignInNames);
				error = "Sign-in failed. Try again.";
			}
			SetSigningIn(false, error);
		}

		void SetSigningIn(bool isSigningIn, string? error)
		{
			_isSigningIn = isSigningIn;
			_signInError = error;
			OnPropertyChanged(nameof(CanSignIn));
			OnPropertyChanged(nameof(SignInLabel));
			OnPropertyChanged(nameof(CatalogStatusMessage));
		}

		void InitializeCatalogRefreshState()
		{
			if (_catalog is IToolCatalogRefreshState refreshState)
			{
				refreshState.OnRefreshStateChanged += OnCatalogRefreshStateChanged;
			}
			OnCatalogRefreshStateChanged();
		}

		void DisposeCatalogRefreshState()
		{
			if (_catalog is IToolCatalogRefreshState refreshState)
			{
				refreshState.OnRefreshStateChanged -= OnCatalogRefreshStateChanged;
			}
		}

		void OnCatalogRefreshStateChanged()
		{
			if (!Dispatcher.UIThread.CheckAccess())
			{
				Dispatcher.UIThread.Post(OnCatalogRefreshStateChanged);
				return;
			}
			if (_disposed)
			{
				return;
			}
			if (_catalog is IToolCatalogRefreshState && !ShowToolExtensions)
			{
				IsRefreshing = IsToolCatalogRefreshing;
			}
			ApplyFilter();
			NotifyCatalogRefreshPresentation();
		}

		partial void OnIsRefreshingChanged(bool value) => NotifyCatalogRefreshPresentation();

		void NotifyCatalogRefreshPresentation()
		{
			OnPropertyChanged(nameof(IsCatalogRefreshing));
			OnPropertyChanged(nameof(IsCatalogLoading));
			OnPropertyChanged(nameof(ShowCatalogStatus));
			OnPropertyChanged(nameof(CatalogStatusTitle));
			OnPropertyChanged(nameof(CatalogStatusMessage));
			OnPropertyChanged(nameof(ShowSignIn));
			OnPropertyChanged(nameof(SignInLabel));
			OnPropertyChanged(nameof(CatalogEmptyTitle));
			OnPropertyChanged(nameof(CatalogEmptyMessage));
		}
	}
}
