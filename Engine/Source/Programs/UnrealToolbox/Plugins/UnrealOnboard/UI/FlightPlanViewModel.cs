// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.ObjectModel;
using System.ComponentModel;
using CommunityToolkit.Mvvm.ComponentModel;
using CommunityToolkit.Mvvm.Input;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>Collects form input and checks its revision before transferring a prepared operation to the runtime.</summary>
partial class FlightPlanViewModel : ObservableObject, IDisposable
{
	readonly IUnrealOnboardCoordinator _coordinator;
	readonly ILogger? _logger;
	readonly bool _acceptOnConfirm;
	readonly CancellationTokenSource _lifetime;
	readonly TaskCompletionSource<OnboardFormResult?> _result = new TaskCompletionSource<OnboardFormResult?>(TaskCreationOptions.RunContinuationsAsynchronously);
	readonly HashSet<string> _editedParameters = new HashSet<string>(StringComparer.Ordinal);
	OnboardInputDraft? _draft;
	bool _closed;
	bool _disposed;
	bool _applyingPreparation;
	bool _accepting;
	bool _loadingInputs;
	int _inputRevision;
	[System.Diagnostics.CodeAnalysis.SuppressMessage("Usage", "CA2213", Justification = "ValidateInputsAsync disposes each source after cancellation completes.")]
	CancellationTokenSource? _inputValidation;
	bool _inputCheckPassed;

	[ObservableProperty]
	string? _inputValidationMessage;

	[ObservableProperty]
	string? _inputDiscoveryMessage;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(CanLaunch))]
	[NotifyPropertyChangedFor(nameof(ShowValidationRetry))]
	bool _isCheckingInputs;

	[ObservableProperty]
	[NotifyPropertyChangedFor(nameof(CanConfirm))]
	[NotifyPropertyChangedFor(nameof(CanLaunch))]
	[NotifyPropertyChangedFor(nameof(ShowValidationRetry))]
	bool _isValidating;

	public bool CanLaunch => CanConfirm && _inputCheckPassed && !IsCheckingInputs;
	public bool ShowValidationRetry => CanConfirm && !_inputCheckPassed && !IsCheckingInputs;
	public string Identifier { get; }
	public bool IsRetry { get; }
	public string RetryGuidance { get; } = "Review the saved settings. Launch starts a new attempt from the beginning and keeps the previous result.";
	public TravelPackage? Package { get; }
	public IReadOnlyList<FlightPlanLeg> Legs { get; }
	public IReadOnlyList<BoardingPassParameterViewModel> Parameters { get; private set; }
	public bool HasParameters => Parameters.Count > 0;
	public Task<OnboardFormResult?> Result => _result.Task;
	public string LaunchButtonText => Legs.Any(leg => leg.Instance is DeployLegViewModel { IsWorkspaceReuseBlocked: true })
		? "Resolve opened files"
		: Legs.Any(leg => leg.Instance is DeployLegViewModel { IsReusingWorkspace: true }) ? "Reuse workspace and launch" : "Launch";
	public bool CanConfirm => !_closed && !_loadingInputs && !IsValidating && Package != null && Legs.Count > 0
		&& Legs.All(leg => leg.Instance.IsValid) && Parameters.All(parameter => parameter.IsValid);

	public event Action<Journey>? Confirmed;
	public event Action? CloseRequested;

	public FlightPlanViewModel(IUnrealOnboardCoordinator coordinator, string identifier, TravelPackage? package,
		IReadOnlyList<FlightPlanLeg> legs, ILogger? logger = null, OnboardInputDraft? prefill = null,
		bool acceptOnConfirm = true, CancellationToken ct = default)
	{
		_coordinator = coordinator;
		_logger = logger;
		_acceptOnConfirm = acceptOnConfirm;
		Identifier = identifier;
		Package = prefill?.Package ?? package;
		Legs = legs;
		IsRetry = prefill?.IsRetry == true;
		BoardingPassParameters parameters = (Package as BoardingPass)?.Parameters ?? BoardingPassParameters.Empty;
		_draft = prefill?.Copy() ?? (Package == null ? null : new OnboardInputDraft(Package)
		{
			Parameters = parameters.CreateValues(),
		});
		if (IsRetry && legs.Any(leg => leg.Instance is DeployLegViewModel) && !_draft!.Values.ContainsKey(OnboardInputNames.ToolId))
		{
			RetryGuidance += " This older journey did not record its deployment-tool selection, so current tool defaults will be used.";
		}
		Parameters = parameters.Definitions.Select(definition => new BoardingPassParameterViewModel(definition,
			definition.IsSecret ? null : _draft?.Parameters.GetValueOrDefault(definition.Argument, definition.Default))).ToArray();
		foreach (FlightPlanLeg leg in Legs)
		{
			if (prefill?.IsRetry == true && leg.Instance is not DeployLegViewModel
				&& !leg.Instance.TryRestoreInputs(prefill.LegInputs.Copy()))
			{
				throw new LegRetryNotSupportedException(leg.Declaration.Type);
			}
		}
		_lifetime = CancellationTokenSource.CreateLinkedTokenSource(ct);
		try
		{
			foreach (FlightPlanLeg leg in Legs)
			{
				if (leg.Instance is DeployLegViewModel deploy)
				{
					deploy.SetFormCancellation(_lifetime.Token);
					deploy.TargetStream = (Package as BoardingPass)?.Stream;
					if (prefill != null)
					{
						deploy.ApplyDraft(prefill);
					}
				}
			}
		}
		catch
		{
			_lifetime.Cancel();
			_lifetime.Dispose();
			throw;
		}
		foreach (BoardingPassParameterViewModel parameter in Parameters)
		{
			parameter.PropertyChanged += OnParameterChanged;
		}
		foreach (FlightPlanLeg leg in Legs)
		{
			leg.Instance.PropertyChanged += OnLegChanged;
		}
		_ = ScheduleInputValidationAsync(300);
	}

	void OnLegChanged(object? sender, PropertyChangedEventArgs e)
	{
		if (e.PropertyName is nameof(DeployLegViewModel.IsReusingWorkspace) or nameof(DeployLegViewModel.IsWorkspaceReuseBlocked))
		{
			OnPropertyChanged(nameof(LaunchButtonText));
		}
		if (sender is ILegEditor editor && editor.IsInputProperty(e.PropertyName))
		{
			_inputRevision++;
			_ = ScheduleInputValidationAsync(300);
		}
		else if (!_applyingPreparation && e.PropertyName == nameof(DeployLegViewModel.WorkspaceCheck)
			&& sender is DeployLegViewModel { WorkspaceCheck: null })
		{
			_ = ScheduleInputValidationAsync(300);
		}
		NotifyLaunchState();
	}

	void OnParameterChanged(object? sender, PropertyChangedEventArgs e)
	{
		if (e.PropertyName == nameof(BoardingPassParameterViewModel.Value) && sender is BoardingPassParameterViewModel parameter)
		{
			_editedParameters.Add(parameter.Definition.Argument);
			_inputRevision++;
			_ = ScheduleInputValidationAsync(300);
			NotifyLaunchState();
		}
	}

	void NotifyLaunchState()
	{
		OnPropertyChanged(nameof(CanConfirm));
		OnPropertyChanged(nameof(CanLaunch));
		OnPropertyChanged(nameof(ShowValidationRetry));
	}

	[RelayCommand]
	public Task CheckInputsAsync() => ScheduleInputValidationAsync(0);

	internal async Task LoadInputsAsync()
	{
		if (_closed || _draft == null)
		{
			return;
		}
		_loadingInputs = true;
		InputDiscoveryMessage = null;
		StopInputValidation();
		_inputCheckPassed = false;
		OnboardInputDraft initialInputs = CaptureDraft(includeLegInputs: false);
		CancellationTokenSource cancellation = CancellationTokenSource.CreateLinkedTokenSource(_lifetime.Token);
		_inputValidation = cancellation;
		IsCheckingInputs = true;
		OnboardInputDescription? description = null;
		try
		{
			NotifyLaunchState();
			cancellation.Token.ThrowIfCancellationRequested();
			description = await _coordinator.DescribeInputsAsync(_draft, cancellation.Token);
			if (_closed || cancellation.IsCancellationRequested || !ReferenceEquals(_inputValidation, cancellation))
			{
				return;
			}
			OnboardInputDraft currentInputs = CaptureDraft(includeLegInputs: false);
			Dictionary<string, string?> values = new Dictionary<string, string?>(description.Draft.Values, StringComparer.Ordinal);
			foreach (KeyValuePair<string, string?> value in currentInputs.Values)
			{
				if (value.Value != initialInputs.Values.GetValueOrDefault(value.Key))
				{
					values[value.Key] = value.Value;
				}
			}
			_draft = description.Draft with
			{
				Values = new ReadOnlyDictionary<string, string?>(values),
				SelectedWorkspace = currentInputs.SelectedWorkspace != initialInputs.SelectedWorkspace
					? currentInputs.SelectedWorkspace : description.Draft.SelectedWorkspace,
			};
			foreach (FlightPlanLeg leg in Legs)
			{
				leg.Instance.PropertyChanged -= OnLegChanged;
				try
				{
					if (leg.Instance is DeployLegViewModel deploy)
					{
						deploy.ApplyDraft(_draft);
					}
				}
				finally
				{
					leg.Instance.PropertyChanged += OnLegChanged;
				}
			}
			OnPropertyChanged(nameof(LaunchButtonText));
			foreach (BoardingPassParameterViewModel parameter in Parameters)
			{
				parameter.PropertyChanged -= OnParameterChanged;
			}
			Parameters = Parameters.Select(parameter => _editedParameters.Contains(parameter.Definition.Argument) ? parameter
				: new BoardingPassParameterViewModel(parameter.Definition, parameter.Definition.IsSecret ? null
					: _draft.Parameters.GetValueOrDefault(parameter.Definition.Argument, parameter.Definition.Default))).ToArray();
			foreach (BoardingPassParameterViewModel parameter in Parameters)
			{
				parameter.PropertyChanged += OnParameterChanged;
			}
			OnPropertyChanged(nameof(Parameters));
			InputDiscoveryMessage = description.Requirements.Count == 0 ? null : string.Join(" ", description.Requirements.Select(requirement => requirement.Message));
		}
		catch (OperationCanceledException) when (cancellation.IsCancellationRequested)
		{
		}
		catch (Exception ex)
		{
			_logger?.LogWarning(ex, "Unable to discover Onboard inputs.");
			if (!_closed && ReferenceEquals(_inputValidation, cancellation))
			{
				InputDiscoveryMessage = "Could not load the boarding-pass inputs. Check the connection and try again.";
			}
		}
		finally
		{
			_loadingInputs = false;
			if (ReferenceEquals(_inputValidation, cancellation))
			{
				_inputValidation = null;
				IsCheckingInputs = false;
				if (!_closed)
				{
					_ = ScheduleInputValidationAsync(0);
				}
			}
			cancellation.Dispose();
			NotifyLaunchState();
		}
	}

	Task ScheduleInputValidationAsync(int delayMs)
	{
		if (_loadingInputs)
		{
			return Task.CompletedTask;
		}
		StopInputValidation();
		InputValidationMessage = null;
		_inputCheckPassed = false;
		NotifyLaunchState();
		if (!CanConfirm || _lifetime.IsCancellationRequested)
		{
			return Task.CompletedTask;
		}
		CancellationTokenSource cancellation = CancellationTokenSource.CreateLinkedTokenSource(_lifetime.Token);
		_inputValidation = cancellation;
		IsCheckingInputs = true;
		return ValidateInputsAsync(delayMs, _inputRevision, cancellation);
	}

	async Task<bool> ValidateEditorsAsync(CancellationToken ct)
	{
		foreach (FlightPlanLeg leg in Legs)
		{
			// Deploy uses the same authoritative preparation as a caller without a form.
			if (leg.Instance is not DeployLegViewModel && !await leg.Instance.ValidateAsync(ct))
			{
				return false;
			}
		}
		ct.ThrowIfCancellationRequested();
		return true;
	}

	async Task ValidateInputsAsync(int delayMs, int revision, CancellationTokenSource cancellation)
	{
		try
		{
			await Task.Delay(delayMs, cancellation.Token);
			if (!await ValidateEditorsAsync(cancellation.Token))
			{
				return;
			}
			OnboardPreparationResult result = await _coordinator.PrepareAsync(CaptureDraft(includeLegInputs: false), cancellation.Token);
			if (ReferenceEquals(_inputValidation, cancellation) && !_closed && revision == _inputRevision)
			{
				ApplyPreparation(result);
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

	OnboardInputDraft CaptureDraft(bool includeLegInputs)
	{
		OnboardInputDraft draft = _draft ?? throw new InvalidOperationException("The flight plan has no package.");
		Dictionary<string, string?> values = new Dictionary<string, string?>(draft.Values, StringComparer.Ordinal);
		OnboardWorkspaceReview? review = draft.WorkspaceReview;
		P4Workspace? selected = draft.SelectedWorkspace;
		FlightPlanContext extraInputs = draft.LegInputs.Copy();
		foreach (FlightPlanLeg leg in Legs)
		{
			if (leg.Instance is DeployLegViewModel deploy)
			{
				values[OnboardInputNames.Port] = deploy.Port;
				values[OnboardInputNames.User] = deploy.User;
				values[OnboardInputNames.Client] = deploy.Client;
				values[OnboardInputNames.Root] = deploy.Root;
				values[OnboardInputNames.ToolId] = deploy.ToolId;
				values[OnboardInputNames.ToolPin] = deploy.PinnedDeploymentId;
				values.Remove(OnboardInputNames.Workspace);
				selected = deploy.SelectedWorkspace;
				review = deploy.WorkspaceCheck is not { IsValid: true } || deploy.Client == null || deploy.Root == null ? null
					: new OnboardWorkspaceReview(deploy.Port, deploy.User, deploy.Client, deploy.Root, (Package as BoardingPass)?.Stream, deploy.WorkspaceCheck);
			}
			else if (includeLegInputs)
			{
				leg.Instance.SeedContext(extraInputs);
			}
		}
		Dictionary<string, BoardingPassParameterValue?> parameters = new Dictionary<string, BoardingPassParameterValue?>(draft.Parameters, StringComparer.Ordinal);
		foreach (BoardingPassParameterViewModel parameter in Parameters)
		{
			if (_editedParameters.Contains(parameter.Definition.Argument) || !parameters.ContainsKey(parameter.Definition.Argument))
			{
				parameters[parameter.Definition.Argument] = parameter.Value;
			}
		}
		return draft with
		{
			Values = new ReadOnlyDictionary<string, string?>(values),
			Parameters = new ReadOnlyDictionary<string, BoardingPassParameterValue?>(parameters),
			SelectedWorkspace = selected,
			WorkspaceReview = review,
			LegInputs = includeLegInputs ? extraInputs : draft.LegInputs,
		};
	}

	void ApplyPreparation(OnboardPreparationResult result)
	{
		int revision = _inputRevision;
		_draft = result.Description.Draft with { WorkspaceReview = result.WorkspaceReview };
		_applyingPreparation = true;
		try
		{
			foreach (DeployLegViewModel deploy in Legs.Select(leg => leg.Instance).OfType<DeployLegViewModel>())
			{
				string? workspaceError = result.Requirements.FirstOrDefault(requirement => requirement.Service == "Perforce"
					|| requirement.Fields.Contains(OnboardInputNames.Root))?.Message;
				deploy.ApplyWorkspaceCheck(result.WorkspaceReview?.Check ?? (workspaceError == null ? null : new P4WorkspaceValidation(workspaceError)));
			}
		}
		finally
		{
			_applyingPreparation = false;
		}
		if (_closed || revision != _inputRevision)
		{
			return;
		}
		_inputCheckPassed = result.Status is OnboardPreparationStatus.Ready or OnboardPreparationStatus.ReviewRequired;
		InputValidationMessage = result.Status == OnboardPreparationStatus.Ready ? null : string.Join(" ", result.Requirements.Select(requirement => requirement.Message));
		NotifyLaunchState();
	}

	[RelayCommand]
	public async Task ConfirmAsync()
	{
		if (!CanConfirm || Package == null || _lifetime.IsCancellationRequested)
		{
			return;
		}
		StopInputValidation();
		InputValidationMessage = null;
		_inputCheckPassed = false;
		IsValidating = true;
		int revision = _inputRevision;
		CancellationToken ct = _lifetime.Token;
		bool accepting = false;
		try
		{
			if (!await ValidateEditorsAsync(ct))
			{
				return;
			}
			OnboardPreparationResult result = await _coordinator.PrepareAsync(CaptureDraft(includeLegInputs: true), ct);
			ct.ThrowIfCancellationRequested();
			if (_closed || revision != _inputRevision)
			{
				return;
			}
			ApplyPreparation(result);
			if (result.Status != OnboardPreparationStatus.Ready || result.Prepared == null)
			{
				return;
			}
			if (_closed || revision != _inputRevision)
			{
				return;
			}
			// No await between the revision check and runtime acceptance.
			accepting = _acceptOnConfirm;
			_accepting = _acceptOnConfirm;
			Journey? journey = _acceptOnConfirm ? _coordinator.Accept(result.Prepared, ct) : null;
			_closed = true;
			_result.TrySetResult(new OnboardFormResult(result.Prepared.Draft.Copy(), journey?.Id));
			_draft = null;
			NotifyLaunchState();
			if (journey != null)
			{
				Confirmed?.Invoke(journey);
			}
			else
			{
				CloseRequested?.Invoke();
			}
		}
		catch (OperationCanceledException) when (ct.IsCancellationRequested)
		{
		}
		catch (Exception ex)
		{
			_logger?.LogWarning(ex, "Unable to confirm the Onboard flight plan.");
			if (!_closed)
			{
				_inputCheckPassed = false;
				InputValidationMessage = accepting ? "Couldn't start the journey. Reopen the flight plan and try again."
					: "Couldn't check the workspace settings. Try Check again.";
			}
		}
		finally
		{
			_accepting = false;
			if (_disposed)
			{
				_result.TrySetResult(null);
			}
			IsValidating = false;
			if (!_closed && revision != _inputRevision)
			{
				_ = ScheduleInputValidationAsync(0);
			}
			if (_disposed)
			{
				_lifetime.Dispose();
			}
		}
	}

	[RelayCommand]
	public void Cancel()
	{
		if (_closed)
		{
			return;
		}
		Dispose();
		NotifyLaunchState();
		CloseRequested?.Invoke();
	}

	public void Dispose()
	{
		if (_disposed)
		{
			return;
		}
		_disposed = true;
		_closed = true;
		_draft = null;
		StopInputValidation();
		_lifetime.Cancel();
		if (!_accepting)
		{
			_result.TrySetResult(null);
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
		foreach (FlightPlanLeg leg in Legs)
		{
			leg.Instance.PropertyChanged -= OnLegChanged;
		}
	}
}
