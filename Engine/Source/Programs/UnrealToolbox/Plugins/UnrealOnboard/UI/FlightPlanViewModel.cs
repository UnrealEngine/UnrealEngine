// Copyright Epic Games, Inc. All Rights Reserved.

using System.ComponentModel;
using Microsoft.Extensions.Logging;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// View-model for the flight-plan form. It owns the journey's configuration data — one <see cref="ILeg"/> section per
/// leg the package declares, each resolved to its registered leg type (D-LC-9). Each section is a leg's own
/// contribution; the flight plan composes them, gates Confirm on their validity, and on confirm freezes them into the
/// journey's shared <see cref="IFlightPlanContext"/> via <see cref="ILeg.SeedContext"/>.
/// It is standalone: it queues the journey on the coordinator directly and raises <see cref="Confirmed"/> /
/// <see cref="CloseRequested"/> so its host window can close (and open the journey window) — it holds no reference
/// to the settings page.
/// </summary>
partial class FlightPlanViewModel : ObservableObject, IDisposable
{
	readonly IUnrealOnboardCoordinator _coordinator;
	readonly BoardingPassParameters _parameters;
	readonly ILogger? _logger;

	[ObservableProperty]
	string? _inputValidationMessage;
	bool _closed;
	bool _disposed;
	int _inputRevision;
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2213", Justification = "ValidateInputsAsync disposes each source in finally after cancellation completes.")]
	CancellationTokenSource? _inputValidation;
	bool _inputCheckPassed;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(CanLaunch))]
	[NotifyPropertyChangedFor(nameof(ShowValidationRetry))]
	bool _isCheckingInputs;

	public bool CanLaunch => CanConfirm && _inputCheckPassed && !IsCheckingInputs;
	public bool ShowValidationRetry => CanConfirm && !_inputCheckPassed && !IsCheckingInputs;

	readonly CancellationTokenSource _lifetime = new CancellationTokenSource();

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(CanConfirm))]
	[NotifyPropertyChangedFor(nameof(CanLaunch))]
	[NotifyPropertyChangedFor(nameof(ShowValidationRetry))]
	bool _isValidating;

	public string Identifier { get; }
	public bool IsRetry { get; }
	public string RetryGuidance { get; } = "Review the saved settings. Launch starts a new attempt from the beginning and keeps the previous result.";

	/// <summary>The resolved package being planned; its read-only summary renders per package type via DataTemplate.</summary>
	public TravelPackage? Package { get; }

	/// <summary>One section per leg the package declares, in declaration order — each the declaring entry paired with the
	/// leg instance it resolved to: the journey's configuration the user edits and the flight plan owns, and the legs the
	/// confirmed journey runs.</summary>
	public IReadOnlyList<ResolvedLeg> Legs { get; }
	public IReadOnlyList<BoardingPassParameterViewModel> Parameters { get; }
	public bool HasParameters => Parameters.Count > 0;
	public string LaunchButtonText => Legs.Any(leg => leg.Instance is DeployLeg { IsWorkspaceReuseBlocked: true })
		? "Resolve opened files"
		: Legs.Any(leg => leg.Instance is DeployLeg { IsReusingWorkspace: true }) ? "Reuse workspace and launch" : "Launch";

	/// <summary>Confirm is allowed once every section holds enough to run.</summary>
	public bool CanConfirm => !_closed && !IsValidating && Package != null && Legs.Count > 0
		&& Legs.All(leg => leg.Instance.IsValid) && Parameters.All(parameter => parameter.IsValid);

	/// <summary>Raised when the user confirms — carries the queued journey so the host opens its window (D-A-14).</summary>
	public event Action<Journey>? Confirmed;

	/// <summary>Raised when the user cancels — the host closes the flight-plan window.</summary>
	public event Action? CloseRequested;

	public FlightPlanViewModel(IUnrealOnboardCoordinator coordinator, string identifier, TravelPackage? package, IReadOnlyList<ResolvedLeg> legs, ILogger? logger = null, IFlightPlanContext? retryInputs = null)
	{
		_coordinator = coordinator;
		_logger = logger;
		Identifier = identifier;
		Package = package;
		Legs = legs;
		IsRetry = retryInputs != null;
		if (retryInputs != null && legs.Any(leg => leg.Instance is DeployLeg) && retryInputs.Get<string>("deploy.tool.id") == null)
		{
			RetryGuidance += " This older journey did not record its deployment-tool selection, so current tool defaults will be used.";
		}
		if (retryInputs != null)
		{
			foreach (ResolvedLeg leg in legs)
			{
				if (!leg.Instance.TryRestoreInputs(retryInputs))
				{
					throw new LegRetryNotSupportedException(leg.Declaration.Type);
				}
			}
		}
		_parameters = package is BoardingPass pass ? pass.Parameters : BoardingPassParameters.Empty;
		IReadOnlyDictionary<string, BoardingPassParameterValue?> values = _parameters.CreateValues();
		Parameters = _parameters.Definitions.Select(definition => new BoardingPassParameterViewModel(definition, retryInputs == null ? values[definition.Argument] : definition.IsSecret ? null : BoardingPassParameters.ReadConfirmed(retryInputs, definition))).ToArray();
		foreach (BoardingPassParameterViewModel parameter in Parameters)
		{
			parameter.PropertyChanged += OnParameterChanged;
		}
		foreach (ResolvedLeg leg in Legs)
		{
			if (leg.Instance is DeployLeg deploy)
			{
				deploy.TargetStream = (package as BoardingPass)?.Stream;
			}
			leg.Instance.PropertyChanged += OnLegChanged;
		}
		if (retryInputs == null && package is BoardingPass newPass)
		{
			IReadOnlyList<DiskUsageRowViewModel> drives = BoardingPassDiskView.EnumerateFixedDrives(null, DriveInfo.GetDrives);
			foreach (DeployLeg deploy in Legs.Select(leg => leg.Instance).OfType<DeployLeg>())
			{
				deploy.SuggestWorkspace(newPass, drives);
			}
		}
		_ = ScheduleInputValidationAsync(300);
	}

	// Re-evaluate whether Confirm is allowed on any change a section raises, over listening for IsValid's name alone:
	// any of a section's fields can move its validity, and the notification itself is the only part ILeg enforces.
	void OnLegChanged(object? sender, PropertyChangedEventArgs e)
	{
		if (e.PropertyName is nameof(DeployLeg.IsReusingWorkspace) or nameof(DeployLeg.IsWorkspaceReuseBlocked))
		{
			OnPropertyChanged(nameof(LaunchButtonText));
		}
		if (sender is ILeg leg && leg.IsInputProperty(e.PropertyName))
		{
			_inputRevision++;
			_ = ScheduleInputValidationAsync(300);
		}
		else if (e.PropertyName == nameof(DeployLeg.WorkspaceCheck) && sender is DeployLeg { WorkspaceCheck: null })
		{
			_ = ScheduleInputValidationAsync(300);
		}
		OnPropertyChanged(nameof(CanConfirm));
		OnPropertyChanged(nameof(CanLaunch));
		OnPropertyChanged(nameof(ShowValidationRetry));
	}

	void OnParameterChanged(object? sender, PropertyChangedEventArgs e)
	{
		if (e.PropertyName == nameof(BoardingPassParameterViewModel.Value))
		{
			_inputRevision++;
			OnPropertyChanged(nameof(CanConfirm));
			OnPropertyChanged(nameof(CanLaunch));
			OnPropertyChanged(nameof(ShowValidationRetry));
		}
	}

	[RelayCommand]
	public Task CheckInputsAsync() => ScheduleInputValidationAsync(0);

	Task ScheduleInputValidationAsync(int delayMs)
	{
		StopInputValidation();
		InputValidationMessage = null;
		_inputCheckPassed = false;
		OnPropertyChanged(nameof(CanLaunch));
		OnPropertyChanged(nameof(ShowValidationRetry));
		if (_closed || IsValidating || Package == null || Legs.Count == 0 || Legs.Any(leg => !leg.Instance.IsValid))
		{
			return Task.CompletedTask;
		}
		CancellationTokenSource cancellation = CancellationTokenSource.CreateLinkedTokenSource(_lifetime.Token);
		_inputValidation = cancellation;
		IsCheckingInputs = true;
		return ValidateInputsAsync(delayMs, cancellation);
	}

	async Task ValidateInputsAsync(int delayMs, CancellationTokenSource cancellation)
	{
		try
		{
			await Task.Delay(delayMs, cancellation.Token);
			bool valid = true;
			foreach (ResolvedLeg leg in Legs)
			{
				if (!await leg.Instance.ValidateAsync(cancellation.Token))
				{
					valid = false;
					break;
				}
			}
			if (ReferenceEquals(_inputValidation, cancellation) && !_closed)
			{
				_inputCheckPassed = valid;
			}
		}
		catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
		{
		}
		catch (Exception ex)
		{
			_logger?.LogWarning(ex, "Unable to validate the Onboard flight plan.");
			if (ReferenceEquals(_inputValidation, cancellation) && !_closed)
			{
				InputValidationMessage = "Couldn't check the workspace settings. Try Check again.";
			}
		}
		finally
		{
			if (ReferenceEquals(_inputValidation, cancellation))
			{
				_inputValidation = null;
				IsCheckingInputs = false;
			}
			cancellation.Dispose();
		}
	}

	void StopInputValidation()
	{
		CancellationTokenSource? cancellation = _inputValidation;
		_inputValidation = null;
		cancellation?.Cancel();
		IsCheckingInputs = false;
	}

	// Confirm builds the journey from the form, queues it on the coordinator, and hands it back so the host opens
	// its window (D-A-14). Guarded on CanConfirm/Package so an invalid or unresolved plan cannot run.
	[RelayCommand]
	public async Task ConfirmAsync()
	{
		if (!CanConfirm || Package == null)
		{
			return;
		}

		StopInputValidation();
		InputValidationMessage = null;
		_inputCheckPassed = false;
		IsValidating = true;
		int revision = _inputRevision;
		P4Workspace?[] reviewedWorkspaces = Legs.Select(leg => (leg.Instance as DeployLeg)?.WorkspaceCheck?.Workspace).ToArray();
		CancellationToken ct = _lifetime.Token;
		try
		{
			foreach (ResolvedLeg leg in Legs)
			{
				if (!await leg.Instance.ValidateAsync(ct))
				{
					return;
				}
			}
		}
		catch (OperationCanceledException) when (_closed)
		{
			return;
		}
		catch (Exception ex)
		{
			_logger?.LogWarning(ex, "Unable to validate the Onboard flight plan before launch.");
			if (!_closed && revision == _inputRevision)
			{
				InputValidationMessage = "Couldn't check the workspace settings. Try Check again.";
			}
			return;
		}
		finally
		{
			IsValidating = false;
			if (!_closed && revision != _inputRevision)
			{
				_ = ScheduleInputValidationAsync(300);
			}
			if (_closed)
			{
				_lifetime.Dispose();
			}
		}
		if (!CanConfirm || revision != _inputRevision)
		{
			return;
		}

		if (!reviewedWorkspaces.SequenceEqual(Legs.Select(leg => (leg.Instance as DeployLeg)?.WorkspaceCheck?.Workspace)))
		{
			_inputCheckPassed = true;
			InputValidationMessage = "Workspace details changed. Review the updated settings, then launch again.";
			OnPropertyChanged(nameof(CanLaunch));
			OnPropertyChanged(nameof(ShowValidationRetry));
			return;
		}

		// Freeze the flight-plan config at confirm: each section writes its confirmed input into the journey's shared
		// store, which the legs read back as they run (D-LC-9), leaving the form itself live and editable.
		FlightPlanContext context = new FlightPlanContext();
		foreach (ResolvedLeg leg in Legs)
		{
			leg.Instance.SeedContext(context);
		}
		_parameters.Confirm(context, Parameters.ToDictionary(parameter => parameter.Definition.Argument, parameter => parameter.Value));

		Journey journey = new Journey(Guid.NewGuid().ToString("N"), Identifier, Package, context, Legs);
		_coordinator.Enqueue(journey);
		_closed = true;
		OnPropertyChanged(nameof(CanConfirm));
		OnPropertyChanged(nameof(CanLaunch));
		OnPropertyChanged(nameof(ShowValidationRetry));
		Confirmed?.Invoke(journey);
	}

	public void Cancel()
	{
		if (_closed)
		{
			return;
		}
		Dispose();
		OnPropertyChanged(nameof(CanConfirm));
		OnPropertyChanged(nameof(CanLaunch));
		OnPropertyChanged(nameof(ShowValidationRetry));
		CloseRequested?.Invoke();
	}

	public void Dispose()
	{
		if (_disposed)
		{
			return;
		}
		_disposed = true;
		StopInputValidation();
		_closed = true;
		if (!_lifetime.IsCancellationRequested)
		{
			_lifetime.Cancel();
		}
		if (!IsValidating)
		{
			_lifetime.Dispose();
		}
		foreach (BoardingPassParameterViewModel parameter in Parameters)
		{
			parameter.PropertyChanged -= OnParameterChanged;
			parameter.ClearSecret();
		}
		foreach (ResolvedLeg leg in Legs)
		{
			leg.Instance.PropertyChanged -= OnLegChanged;
		}
	}
}

sealed class LegRetryNotSupportedException : Exception
{
	public LegRetryNotSupportedException(string type)
		: base($"The '{type}' step does not support restoring saved inputs. Start a new journey from the catalog.") { }
}
