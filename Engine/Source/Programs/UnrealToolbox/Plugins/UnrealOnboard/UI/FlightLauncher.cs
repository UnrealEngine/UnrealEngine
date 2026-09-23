// Copyright Epic Games, Inc. All Rights Reserved.

using Microsoft.Extensions.Logging;

namespace UnrealToolbox.Plugins.UnrealOnboard;

/// <summary>
/// Opens flight-plan and journey windows through <see cref="IToolboxPluginHost.ShowWindow"/>.
/// Catalog actions and deep links resolve a pass through <see cref="OpenFlightPlanAsync"/>.
/// <see cref="RetryJourney"/> reuses the journey's saved pass and inputs. The host owns the windows.
/// </summary>
sealed class FlightLauncher
{
	readonly UnrealOnboardCoordinator _coordinator;
	readonly P4BoardingPassSource _p4Source;
	readonly Func<LegRegistry> _legRegistryFactory;
	readonly IToolboxPluginHost _host;
	readonly ILogger<FlightLauncher> _logger;
	readonly HashSet<string> _retrying = new HashSet<string>(StringComparer.Ordinal);

	public event Action<string>? JourneyNavigationRequested;

	public FlightLauncher(UnrealOnboardCoordinator coordinator, P4BoardingPassSource p4Source, Func<LegRegistry> legRegistryFactory, IToolboxPluginHost host, ILogger<FlightLauncher> logger)
	{
		_coordinator = coordinator;
		_p4Source = p4Source;
		_legRegistryFactory = legRegistryFactory;
		_host = host;
		_logger = logger;
	}

	/// <summary>
	/// Resolves the pass by identifier against the catalog, then shows its pre-filled flight-plan window (D-A-14). A
	/// pass that no longer resolves, or whose ticket cannot be fetched/parsed, surfaces as a warning window here
	/// (D-A-18) rather than opening the flight plan.
	/// </summary>
	public async void OpenFlightPlanAsync(string identifier)
	{
		TravelPackage package;
		try
		{
			package = await _coordinator.ResolveAsync(identifier, CancellationToken.None);
		}
		catch (PackageNotFoundException)
		{
			// D-A-18: a deep link (or catalog select) to a pass that no longer resolves surfaces as a persistent,
			// dismissible warning window (a toast can be missed) — there is no page in this flow to host an inline error.
			ShowMessage("Boarding pass not found",
				$"No boarding pass with the identifier '{identifier}' is in the catalog. Check the identifier under Settings -> Catalog sources and try again.");
			return;
		}
		catch (PackageResolutionException ex)
		{
			// D-A-18: the pass is listed but its ticket could not be fetched/parsed (e.g. Perforce unavailable) — the
			// typed failure surfaces at the point of use with its specific cause rather than failing silently.
			ShowMessage("Boarding pass unavailable", ex.Message);
			return;
		}
		catch (Exception ex)
		{
			// async void backstop: an unexpected failure degrades to a dismissible warning rather than escaping onto
			// the dispatcher (which faults the whole host).
			_logger.LogError(ex, "Failed to resolve the flight plan for '{Identifier}'.", identifier);
			ShowMessage("Couldn't open boarding pass",
				$"Something went wrong opening the boarding pass '{identifier}'. See the log for details.");
			return;
		}

		try
		{
			// The package declares its own legs; each declared type resolves to exactly one registered leg type by key
			// (D-LC-9). The registry is built here, per launch, so this flight plan gets its own leg instances.
			IReadOnlyList<ResolvedLeg> legs = _legRegistryFactory().Resolve(package.Legs);

			FlightPlanViewModel vm = new FlightPlanViewModel(_coordinator, identifier, package, legs, _logger);
			ShowFlightPlan(vm);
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
	}

	/// <summary>
	/// Fetches the boarding pass at a Perforce depot path and ingests it into the catalog — the same ingest a dropped
	/// file takes, so the pass gets a catalog entry identified by its file name — then opens its flight plan by that
	/// identifier. A ticket that cannot be fetched, or content no parser recognizes, surfaces as a warning window naming
	/// the depot path (D-A-18) rather than opening the flight plan.
	/// </summary>
	public async void OpenFlightPlanFromDepotPathAsync(string depotPath)
	{
		CatalogEntry? entry;
		try
		{
			string? ticket = await _p4Source.FetchTicketTextAsync(depotPath, CancellationToken.None);
			if (ticket == null)
			{
				ShowMessage("Boarding pass unavailable",
					$"Could not fetch the boarding pass from Perforce. Check that you are signed in to Perforce and that the depot path '{depotPath}' exists.");
				return;
			}
			// The depot path's leaf name plays the part a dropped file's name plays, so the same identifier is derived
			// either way a given pass arrives.
			entry = _coordinator.IngestContent(depotPath[(depotPath.LastIndexOf('/') + 1)..], ticket);
		}
		catch (Exception ex)
		{
			// async void backstop: an unexpected failure degrades to a dismissible warning rather than escaping onto
			// the dispatcher (which faults the whole host).
			_logger.LogError(ex, "Failed to add the boarding pass at '{DepotPath}' to the catalog.", depotPath);
			ShowMessage("Couldn't open boarding pass",
				$"Something went wrong opening the boarding pass at '{depotPath}'. See the log for details.");
			return;
		}

		if (entry == null)
		{
			ShowMessage("Boarding pass unavailable",
				$"The file at '{depotPath}' is not a recognized boarding pass.");
			return;
		}

		OpenFlightPlanAsync(entry.Identifier);
	}

	public void RetryJourney(Journey journey)
	{
		if (journey.State is not (JourneyState.Failed or JourneyState.Cancelled) || !_retrying.Add(journey.Id))
		{
			return;
		}
		try
		{
			IReadOnlyList<ResolvedLeg> legs = _legRegistryFactory().Resolve(journey.Pass.Legs);
			FlightPlanContext inputs = new FlightPlanContext(journey.Context.Snapshot());
			FlightPlanViewModel vm = new FlightPlanViewModel(_coordinator, journey.DisplayName, journey.Pass, legs, _logger, inputs);
			ShowFlightPlan(vm, () => _retrying.Remove(journey.Id));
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

	void ShowFlightPlan(FlightPlanViewModel vm, Action? closed = null)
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
