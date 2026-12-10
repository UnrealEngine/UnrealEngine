// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Opens flight-plan and journey windows through <see cref="IToolboxPluginHost.ShowWindow"/>.
/// Catalog actions and deep links resolve a pass through <see cref="OpenFlightPlanAsync"/> or
/// <see cref="OpenFlightPlanFromDepotPathAsync"/>.
/// <see cref="RetryJourneyAsync"/> reuses the journey's saved pass and inputs. The host owns the windows.
/// </summary>
sealed class FlightLauncher
{
	readonly UnrealOnboardCoordinator _coordinator;
	readonly P4BoardingPassSource _p4Source;
	readonly Func<LegRegistry> _legRegistryFactory;
	readonly IToolboxPluginHost _host;
	readonly ILogger<FlightLauncher> _logger;
	readonly Func<DeployLegViewModel> _deployEditorFactory;
	readonly HashSet<string> _retrying = new HashSet<string>(StringComparer.Ordinal);

	public event Action<string>? JourneyNavigationRequested;

	public FlightLauncher(UnrealOnboardCoordinator coordinator, P4BoardingPassSource p4Source, Func<LegRegistry> legRegistryFactory, IToolboxPluginHost host, ILogger<FlightLauncher> logger, Func<DeployLegViewModel> deployEditorFactory)
	{
		_coordinator = coordinator;
		_p4Source = p4Source;
		_legRegistryFactory = legRegistryFactory;
		_host = host;
		_logger = logger;
		ArgumentNullException.ThrowIfNull(deployEditorFactory);
		_deployEditorFactory = deployEditorFactory;
	}

	/// <summary>
	/// Resolves the pass by identifier against the catalog, then shows its pre-filled flight-plan window (D-A-14). A
	/// pass that no longer resolves, or whose ticket cannot be fetched/parsed, surfaces as a warning window here
	/// (D-A-18) rather than opening the flight plan.
	/// </summary>
	public async void OpenFlightPlanAsync(string identifier)
		=> await OpenFlightPlanCoreAsync(identifier, ct => _coordinator.ResolveAsync(identifier, ct), _ => identifier);

	/// <summary>
	/// Fetches the boarding pass at a Perforce depot path and shows its flight plan under the depot path as its
	/// identifier. The pass stays in memory: anyone who can write that depot path controls its content, so a link must
	/// not add a catalog entry or replace one. The window heading is the pass label, or the depot file name when the
	/// pass has none, because the window sizes to its content and a full depot path would widen it. A ticket that
	/// cannot be fetched or parsed surfaces as a warning window naming the depot path (D-A-18) rather than opening the
	/// flight plan. After a fetched pass opens, the copy that earlier versions saved for the link is removed.
	/// </summary>
	public async void OpenFlightPlanFromDepotPathAsync(string depotPath)
	{
		string fileName = depotPath[(depotPath.LastIndexOf('/') + 1)..];
		if (await OpenFlightPlanCoreAsync(depotPath, ct => _p4Source.ResolveDepotPathAsync(depotPath, ct), package => package.Label ?? fileName))
		{
			await RemoveLinkCopyAsync(depotPath, fileName);
		}
	}

	// Earlier versions saved a link's pass in file-passes under the depot file name, where it no longer updates from the
	// depot. A file there whose text is a revision of that depot file is such a copy. Matching the text keeps a link from
	// removing a pass that the user added under the same name. The check runs after the flight plan opens because it
	// can print every revision.
	async Task RemoveLinkCopyAsync(string depotPath, string fileName)
	{
		try
		{
			if (await _coordinator.RemoveFileIfAsync(fileName, (text, ct) => _p4Source.IsDepotRevisionAsync(depotPath, text, ct), CancellationToken.None))
			{
				_logger.LogInformation("Removed the file boarding pass '{FileName}' that an earlier link to '{DepotPath}' saved.", fileName, depotPath);
			}
		}
		catch (Exception ex)
		{
			// async void backstop: a failed cleanup leaves the copy in place and stays off the dispatcher.
			_logger.LogWarning(ex, "Failed to remove the saved copy of the boarding pass at '{DepotPath}'.", depotPath);
		}
	}

	// Returns whether the pass resolved, including when its flight plan then fails to open.
	async Task<bool> OpenFlightPlanCoreAsync(string identifier, Func<CancellationToken, Task<TravelPackage>> resolve, Func<TravelPackage, string> heading)
	{
		TravelPackage package;
		try
		{
			package = await resolve(CancellationToken.None);
		}
		catch (PackageNotFoundException)
		{
			// D-A-18: a deep link (or catalog select) to a pass that no longer resolves surfaces as a persistent,
			// dismissible warning window (a toast can be missed) — there is no page in this flow to host an inline error.
			ShowMessage("Boarding pass not found",
				$"No boarding pass with the identifier '{identifier}' is in the catalog. Check the identifier under Settings -> Catalog sources and try again.");
			return false;
		}
		catch (PackageResolutionException ex)
		{
			// D-A-18: the pass is listed but its ticket could not be fetched/parsed (e.g. Perforce unavailable) — the
			// typed failure surfaces at the point of use with its specific cause rather than failing silently.
			ShowMessage("Boarding pass unavailable", ex.Message);
			return false;
		}
		catch (Exception ex)
		{
			// async void backstop: an unexpected failure degrades to a dismissible warning rather than escaping onto
			// the dispatcher (which faults the whole host).
			_logger.LogError(ex, "Failed to resolve the flight plan for '{Identifier}'.", identifier);
			ShowMessage("Couldn't open boarding pass",
				$"Something went wrong opening the boarding pass '{identifier}'. See the log for details.");
			return false;
		}

		try
		{
			FlightPlanViewModel vm = CreateForm(heading(package), new OnboardInputDraft(package));
			ShowFlightPlan(vm);
			await vm.LoadInputsAsync();
		}
		catch (LegTypeNotRegisteredException ex)
		{
			// D-A-18: the pass resolved, but it declares a leg no registered leg type implements — surfaced naming that
			// type rather than opening a flight plan whose journey cannot run.
			ShowMessage("Boarding pass unavailable",
				$"The boarding pass '{identifier}' declares a leg of type '{ex.Type}', which this version of Unreal Toolbox does not support. Check that Unreal Toolbox is up to date.");
		}
		catch (DuplicateDeclaredLegException ex)
		{
			// D-A-18: the pass declares one leg type twice, which no leg set can honour — the typed failure surfaces with
			// its specific cause (both entry ids) rather than composing a flight plan that misrepresents the pass.
			ShowMessage("Boarding pass unavailable", ex.Message);
		}
		catch (Exception ex)
		{
			// async void backstop for the compose/show path: keep an unexpected failure off the dispatcher.
			_logger.LogError(ex, "Failed to open the flight-plan window for '{Identifier}'.", identifier);
			ShowMessage("Couldn't open boarding pass",
				$"Something went wrong opening the boarding pass '{identifier}'. See the log for details.");
		}
		return true;
	}

	public async void RetryJourneyAsync(Journey journey)
	{
		if (journey.State is not (JourneyState.Failed or JourneyState.Cancelled) || !_retrying.Add(journey.Id))
		{
			return;
		}
		try
		{
			OnboardInputDraft draft = _coordinator.CreateRetryDraft(journey);
			FlightPlanViewModel vm = CreateForm(journey.DisplayName, draft);
			ShowFlightPlan(vm, () => _retrying.Remove(journey.Id));
			await vm.LoadInputsAsync();
		}
		catch (LegTypeNotRegisteredException ex)
		{
			_retrying.Remove(journey.Id);
			ShowMessage("Retry unavailable", $"The saved boarding pass needs the '{ex.Type}' step, which this version of Toolbox does not support.");
		}
		catch (LegRetryNotSupportedException ex)
		{
			_retrying.Remove(journey.Id);
			ShowMessage("Retry unavailable", ex.Message);
		}
		catch (Exception ex)
		{
			_retrying.Remove(journey.Id);
			_logger.LogWarning(ex, "Unable to prepare a retry for journey {JourneyId}.", journey.Id);
			ShowMessage("Retry unavailable", "The saved configuration could not be restored. Check that Toolbox is up to date, or start a new journey from the catalog. See the log for details.");
		}
	}

	/// <summary>Collects optional user input. Exactly one owner accepts, selected before the form opens.</summary>
	public async Task<OnboardFormResult?> ShowFlightPlanAsync(OnboardInputDraft draft, bool acceptOnConfirm = true, CancellationToken ct = default)
	{
		ct.ThrowIfCancellationRequested();
		TaskCompletionSource<FlightPlanViewModel> opened = new TaskCompletionSource<FlightPlanViewModel>(TaskCreationOptions.RunContinuationsAsynchronously);
		IToolboxWindow? window = null;
		using CancellationTokenRegistration registration = ct.Register(() =>
		{
			opened.TrySetCanceled(ct);
			JourneyDispatch.Post(() => window?.Close());
		});
		JourneyDispatch.Post(() =>
		{
			try
			{
				ct.ThrowIfCancellationRequested();
				FlightPlanViewModel form = CreateForm(draft.Package.Label ?? draft.Package.Identifier, draft, acceptOnConfirm, ct);
				window = ShowFlightPlan(form);
				if (ct.IsCancellationRequested)
				{
					window.Close();
					ct.ThrowIfCancellationRequested();
				}
				_ = form.LoadInputsAsync();
				if (!opened.TrySetResult(form))
				{
					window.Close();
				}
			}
			catch (OperationCanceledException) when (ct.IsCancellationRequested)
			{
				opened.TrySetCanceled(ct);
			}
			catch (Exception ex)
			{
				if (!opened.TrySetException(ex))
				{
					_logger.LogWarning(ex, "Unable to open the Onboard input window after cancellation.");
				}
			}
		});
		FlightPlanViewModel vm = await opened.Task;
		OnboardFormResult? result = await vm.Result;
		if (result == null)
		{
			ct.ThrowIfCancellationRequested();
		}
		return result;
	}

	FlightPlanViewModel CreateForm(string identifier, OnboardInputDraft draft, bool acceptOnConfirm = true, CancellationToken ct = default)
	{
		IReadOnlyList<ResolvedLeg> resolved = _legRegistryFactory().Resolve(draft.Package.Legs);
		IReadOnlyList<FlightPlanLeg> editors = resolved.Select(leg =>
		{
			ILegEditor editor = leg.Instance is DeployLeg ? _deployEditorFactory()
				: leg.Instance as ILegEditor ?? throw new InvalidOperationException($"No form editor is registered for '{leg.Declaration.Type}'.");
			return new FlightPlanLeg(leg.Declaration, editor);
		}).ToArray();
		return new FlightPlanViewModel(_coordinator, identifier, draft.Package, editors, _logger, draft, acceptOnConfirm, ct);
	}

	public void OpenJourneyLogLocation(string journeyId)
		=> RevealDirectory(() => _coordinator.GetJourneyDirectory(journeyId));

	public void OpenJourneysRootLocation()
		=> RevealDirectory(() =>
		{
			DirectoryReference directory = _coordinator.GetJourneysRootDirectory();
			DirectoryReference.CreateDirectory(directory);
			return directory;
		});

	void RevealDirectory(Func<DirectoryReference> getDirectory)
	{
		try
		{
			DirectoryReference directory = getDirectory();
			if (DirectoryReference.Exists(directory))
			{
				_host.RevealInFileBrowser(directory.FullName);
			}
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "Unable to open the Onboard folder.");
		}
	}

	IToolboxWindow ShowFlightPlan(FlightPlanViewModel vm, Action? closed = null)
	{
		try
		{
			IToolboxWindow window = _host.ShowWindow(new FlightPlanView { DataContext = vm }, "Unreal Toolbox");
			window.Closed += () =>
			{
				vm.Dispose();
				closed?.Invoke();
			};
			vm.CloseRequested += window.Close;
			vm.Confirmed += journey =>
			{
				window.Close();
				ShowJourneyInToolbox(journey);
			};
			return window;
		}
		catch
		{
			vm.Dispose();
			throw;
		}
	}
	/// <summary>Shows the confirmed journey on the embedded Journeys page.</summary>
	public void ShowJourneyInToolbox(Journey journey)
	{
		JourneyDispatch.Post(() =>
		{
			try
			{
				_host.OpenPluginSettings(typeof(UnrealOnboardPlugin));
				JourneyNavigationRequested?.Invoke(journey.Id);
			}
			catch (Exception ex)
			{
				_logger.LogError(ex, "Failed to show the journey in Toolbox for '{JourneyId}'.", journey.Id);
			}
		});
	}

	/// <summary>
	/// Opens an existing journey (live or past) in its own branded window, cloning its view-model off the UI thread
	/// first because the clone renders the journey's whole output, which can be large. A clone or window failure degrades to a logged
	/// no-op rather than escaping onto the dispatcher.
	/// </summary>
	public async void OpenJourneyWindowAsync(JourneyViewModel source)
	{
		try
		{
			JourneyViewModel vm = await Task.Run(source.CloneForWindow);
			Show(vm);
		}
		catch (Exception ex)
		{
			_logger.LogError(ex, "Failed to open the journey window for '{JourneyId}'.", source.Id);
		}
	}

	// Hosts an already-built journey view-model in a branded window. The window owns and disposes it after a successful
	// transfer. Otherwise this method disposes it before returning the failure to the caller for logging.
	void Show(JourneyViewModel vm)
	{
		try
		{
			IToolboxWindow window = _host.ShowWindow(new JourneyDetailView { DataContext = vm }, $"Unreal Toolbox — {vm.Title}");
			window.Closed += vm.Dispose;
		}
		catch
		{
			vm.Dispose();
			throw;
		}
	}

	// Shows a persistent, dismissible warning in its own branded window (D-A-18) — a toast can be missed. Offers a
	// "Browse catalog" action that opens the main UI on the Unreal Onboard page so the user can find a valid id.
	void ShowMessage(string heading, string body)
	{
		try
		{
			MessageViewModel vm = new MessageViewModel(heading, body, canBrowse: true);
			IToolboxWindow window = _host.ShowWindow(new MessageView { DataContext = vm }, "Unreal Toolbox");
			vm.CloseRequested += window.Close;
			vm.BrowseRequested += () =>
			{
				_host.OpenPluginSettings(typeof(UnrealOnboardPlugin));
				window.Close();
			};
		}
		catch (Exception ex)
		{
			_logger.LogError(ex, "Failed to open the Unreal Onboard message window.");
		}
	}
}
