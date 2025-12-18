// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameFeatureStateHandleReferenceController.h"
#include "GameFeatureStateHandleReferenceControllerInternal.h"
#include "GameFeaturePluginOperationResult.h"
#include "Algo/TopologicalSort.h"
#include "GameFeaturesSubsystem.h"
#include "Logging/LogMacros.h"
#include "Interfaces/IPluginManager.h"
#include "PluginReferenceDescriptor.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Modules/ModuleManager.h"
#include "Misc/ScopeLock.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogGameFeatureStateHandle, Log, All);

// A quick way for now to disable and fallback to how things are now
// something to remove as this system is proved out
static bool GGameFeatureStateHandleEnabled = UE_CLIENT || UE_SERVER;
static FAutoConsoleVariableRef CVarGameFeatureStateHandleEnabled(
	TEXT("GameFeatureStateHandle.Enabled"),
	GGameFeatureStateHandleEnabled,
	TEXT("Enable GameFeatureStateHandle owning the lifetime of GFPs. Disable if you want to disable the clean up code for the controller"),
	ECVF_Default
);

static FString GetPluginNameFromURL(const FString& PluginURL)
{
	FGameFeaturePluginIdentifier GFPId(PluginURL);
	return FString(GFPId.GetPluginName());
}

void FGameFeatureStateRefCount::AddRef(const FGameFeatureStateHandle& StateHandle, EGameFeaturePluginState InDestPluginState)
{
	EGameFeaturePluginState& DestPluginState = OwnerToDestState.FindOrAdd(StateHandle);
	if (InDestPluginState > DestPluginState)
	{
		DestPluginState = InDestPluginState;
	}

	if (DestPluginState > HighestDestPluginState)
	{
		HighestDestPluginState = DestPluginState;
	}
}

bool FGameFeatureStateRefCount::RemoveRefAndRequiresDowngrading(const FGameFeatureStateHandle& StateHandle)
{
	bool bNeedsDowngrading = false;

	EGameFeaturePluginState RefDestStateRemoved = EGameFeaturePluginState::Uninitialized;
	if (OwnerToDestState.RemoveAndCopyValue(StateHandle, RefDestStateRemoved))
	{
		// We just removed a ref count to the highest plugin state, have to find the next highest
		if (RefDestStateRemoved >= HighestDestPluginState)
		{
			// find the next highest dest plugin state and check if its lower or equal to our current
			EGameFeaturePluginState NextHighestDestPluginState = EGameFeaturePluginState::Installed;
			for (const TPair<FGameFeatureStateHandle, EGameFeaturePluginState>& OwnerState : OwnerToDestState)
			{
				if (OwnerState.Value > NextHighestDestPluginState)
				{
					NextHighestDestPluginState = OwnerState.Value;

					// cant be higher then this, so break early
					if (NextHighestDestPluginState >= EGameFeaturePluginState::Active)
					{
						break;
					}
				}
			}

			// Our next highest dest plugin state found in our map of owners is lower then the one we just removed and requires downgrading
			if (NextHighestDestPluginState < HighestDestPluginState)
			{
				HighestDestPluginState = NextHighestDestPluginState;
				bNeedsDowngrading = true;
			}
		}
	}

	// if our highest plugin state has changed to a lower plugin state we need to downgrade this plugin to the new highest
	return bNeedsDowngrading;
}

bool FGameFeatureStateRefCount::GetHighestRefCountDestPluginState(EGameFeaturePluginState& OutDestPluginState) const
{
	if (OwnerToDestState.IsEmpty())
	{
		OutDestPluginState = EGameFeaturePluginState::Uninitialized;
		return false;
	}

	OutDestPluginState = HighestDestPluginState;
	return true;
}

bool FGameFeatureStateRefCount::IsEmpty() const
{
	return OwnerToDestState.IsEmpty();
}

FString FGameFeatureStateRefCount::ToString() const
{
	TStringBuilder<512> Out;
	Out.Appendf(TEXT("{ MinState: (%s) Owners (%i): "), *UE::GameFeatures::ToString(HighestDestPluginState), OwnerToDestState.Num());
	for (const TPair<FGameFeatureStateHandle, EGameFeaturePluginState>& OwnerState : OwnerToDestState)
	{
		Out.Appendf(TEXT("(%s (%s)"), *OwnerState.Key.GetOwner(), *UE::GameFeatures::ToString(OwnerState.Value));
	}
	Out.Append(TEXT("}"));

	return Out.ToString();
}

// Only needed for ChangeTargetState when we downgrade states
static bool PluginStateToTargetState(EGameFeaturePluginState PluginState, EGameFeatureTargetState& OutTargetState)
{
	switch (PluginState)
	{
	case EGameFeaturePluginState::Installed:
		OutTargetState = EGameFeatureTargetState::Installed;
		return true;
	case EGameFeaturePluginState::Registered:
		OutTargetState = EGameFeatureTargetState::Registered;
		return true;
	case EGameFeaturePluginState::Loaded:
		OutTargetState = EGameFeatureTargetState::Loaded;
		return true;
	case EGameFeaturePluginState::Active:
		OutTargetState = EGameFeatureTargetState::Active;
		return true;
	default:
		break;
	}

	OutTargetState = EGameFeatureTargetState::Installed;
	return false;
}

FGameFeatureStateHandleReferenceController::FGameFeatureStateHandleReferenceController()
	: Internal(MakeUnique<FGameFeatureStateHandleReferenceControllerInternal>())
{
	IConsoleManager::Get().RegisterConsoleCommand(
		TEXT("ListGameFeatureStateHandles"),
		TEXT("List all the GameFeature StateHandles and their RefCounts"),
		FConsoleCommandWithWorldArgsAndOutputDeviceDelegate::CreateLambda([this](const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
		{
			Internal->ListGameFeatureStateHandles(Args, World, Ar);
		}),
		ECVF_Default);
}

FGameFeatureStateHandleReferenceController& FGameFeatureStateHandleReferenceController::Get()
{
	static FGameFeatureStateHandleReferenceController Singleton;
	return Singleton;
}

bool FGameFeatureStateHandleReferenceController::IsLifetimeControlEnabled()
{
	return GGameFeatureStateHandleEnabled;
}

void FGameFeatureStateHandleReferenceController::RegisterNewStateHandle(const FGameFeatureStateHandle& StateHandle)
{
	FScopeLock Lock(&Internal->StateHandlesLock);
	if (Internal->StateHandles.Contains(StateHandle))
	{
		UE_LOG(LogGameFeatureStateHandle, Error, TEXT("Registering a StateHandle that already exists, each StateHandle should be uniquely added"));
		return;
	}

	UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("Registered new StateHandle: %s"), *StateHandle.ToString());

	Internal->StateHandles.Emplace(StateHandle);
}

void FGameFeatureStateHandleReferenceController::UnregisterStateHandle(FGameFeatureStateHandle& StateHandle)
{
	FScopeLock Lock(&Internal->StateHandlesLock);
	UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("Unregistereing and invalidating StateHandle: %s %i"), *StateHandle.ToString(), Internal->StateHandles.Num());

	Internal->StateHandles.Remove(StateHandle);
	StateHandle.Invalidate();
}

// TODO possibly its faster/better to write an EnumerateOverDepends + a lambda callback to avoid storing a data structure to return
static TMap<FString, EGameFeaturePluginState> CollectDependencies(const FString& GameFeaturePluginURL, EGameFeaturePluginState PluginState)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(GameFeatureStateHandle_CollectDependencies);

	UGameFeaturesSubsystem& GameFeatures = UGameFeaturesSubsystem::Get();
	TMap<FString, EGameFeaturePluginState> OutDependencies;
	OutDependencies.Add(GameFeaturePluginURL, PluginState);

	TArray<FString> DFSStack;
	DFSStack.Add(GameFeaturePluginURL);
	while (!DFSStack.IsEmpty())
	{
		const FString CurrentPluginURL = DFSStack.Pop(EAllowShrinking::No);
		EGameFeaturePluginState CurrentPluginRequiredState = EGameFeaturePluginState::Registered;

		// Find our current minimal required state from out depends for this plugin, to check our depends to see if their minimal state may be active or registered
		if (EGameFeaturePluginState* CurrentPluginState = OutDependencies.Find(CurrentPluginURL))
		{
			CurrentPluginRequiredState = *CurrentPluginState;
		}

		FGameFeaturePluginDetails PluginDetails;
		UGameFeaturesSubsystem::Get().GetGameFeaturePluginDetails(CurrentPluginURL, PluginDetails);

		// For our current plugin, iterate over its depends
		//   if our current plugin is set to be active and the depends has bShouldActivate
		//     Make minimual required state for the depends be Active
		//   else
		//     Miniumual required state is Registered
		//
		// We need to check if our Depends is already in our OutDepends, and if its new minimual required state is higher
		// then the one stored in our Out, due to the current plugin has a higher required state we need to update our minimual required state
		for (const FGameFeaturePluginReferenceDetails& Dependency : PluginDetails.PluginDependencies)
		{
			FString DependsPluginURL;
			if (GameFeatures.GetPluginURLByName(Dependency.PluginName, DependsPluginURL))
			{
				FGameFeaturePluginDetails DependsPluginDetails;
				if (UGameFeaturesSubsystem::Get().GetGameFeaturePluginDetails(DependsPluginURL, DependsPluginDetails))
				{
					// Lets assume our AutoState as our plugins minimal state, if we are installed as an AutoState we are Registered here since we our parent here is at least registered
					EGameFeaturePluginState DependsMinimualRequiredState = UGameFeaturesSubsystem::ConvertInitialFeatureStateToTargetState(DependsPluginDetails.BuiltInAutoState);
					if (DependsMinimualRequiredState <= EGameFeaturePluginState::Registered)
					{
						DependsMinimualRequiredState = EGameFeaturePluginState::Registered;
					}

					if (Dependency.bShouldActivate && CurrentPluginRequiredState == EGameFeaturePluginState::Active)
					{
						DependsMinimualRequiredState = EGameFeaturePluginState::Active;
					}

					if (EGameFeaturePluginState* DependsRequiredState = OutDependencies.Find(DependsPluginURL))
					{
						// If we have already been set as a depends with a lower required state, but find we must be at a higher state
						// then update our required minimum state to the new one
						if (DependsMinimualRequiredState > *DependsRequiredState)
						{
							*DependsRequiredState = DependsMinimualRequiredState;
						}
					}
					else
					{
						DFSStack.Add(DependsPluginURL);
						OutDependencies.Add(DependsPluginURL, DependsMinimualRequiredState);
					}
				}
			}
		}
	}

	return OutDependencies;
}

/** Adds a reference count to a PluginState to a GFP and owned by a StateHandle (GUID)
*    - From the StateHandle (GUID) get the Internal Handle
*    - If collecting all the depends for the GFP, collect them all + their current plugin state (this may be incorrect, and needs to be refreshed later)
*    - For each GFP + depends:
*      - Update the RefCount for the GFP with the StateHandle (GUID) + PluginState. Each RefCount can only hold a count for a StateHandle (GUID) + PluginState, no dup StateHandle (GUID) + different plugin states are allowed
*      - Add or Update the Internal Handle to own a GFP at a PluginState
*/
void FGameFeatureStateHandleReferenceController::AddOrUpdateReference(const FGameFeatureStateHandle& StateHandle, const FString& GameFeaturePluginURL, EGameFeaturePluginState PluginState, bool bCollectDepends)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(GameFeatureStateHandle_AddReference);

	if (!StateHandle.IsValid())
	{
		UE_LOG(LogGameFeatureStateHandle, Error, TEXT("State Handle was not found valid. Make sure you called ::Create when using GameFeatureStateHandle so it gets registered"));
		return;
	}

	// since we have callbacks setup to update the ref here, if we are in the process of transitioning GFPs, but then exit the game triggering this callback, avoid doing anything here
	if (IsEngineExitRequested())
	{
		return;
	}

	FScopeLock Lock(&Internal->StateHandlesLock);
	FGameFeatureStateHandleInternal* InternalHandle = Internal->StateHandles.Find(StateHandle);
	if (InternalHandle == nullptr)
	{
		UE_LOG(LogGameFeatureStateHandle, Error, TEXT("Internal State Handle was not found for State Handle past in. Make sure you called ::Create when using GameFeatureStateHandle so it gets registered (%s)"), *StateHandle.ToString());
		return;
	}

	UGameFeaturesSubsystem& GameFeatures = UGameFeaturesSubsystem::Get();

	TMap<FString, EGameFeaturePluginState> AllGFPDependencies;
	if (bCollectDepends && StateHandle.TrackDependencies() && PluginState > EGameFeaturePluginState::Installed) // only being registered or higher requires depends to be around
	{
		AllGFPDependencies = CollectDependencies(GameFeaturePluginURL, PluginState);
	}
	else
	{
		AllGFPDependencies.Add(GameFeaturePluginURL, PluginState);
	}

	UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("Adding reference to %s (%s) and depends. Self + Depends count: %i"), *GetPluginNameFromURL(GameFeaturePluginURL), *UE::GameFeatures::ToString(PluginState), AllGFPDependencies.Num());
	for (const TPair<FString, EGameFeaturePluginState>& Depends : AllGFPDependencies)
	{
		// Update our GFPUrl -> RefCount mapping
		FGameFeatureStateRefCount& DependsRefCount = Internal->GFPReferenceCount.FindOrAdd(Depends.Key);
		DependsRefCount.AddRef(StateHandle, Depends.Value);

		// Add or Update our InternalHandle on the Depends it requires at a min state
		InternalHandle->AddOrUpdateOwnershipIfHighestDestState(Depends.Key, Depends.Value);

		UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("  depends %s (%s) After %s"), *GetPluginNameFromURL(Depends.Key), *UE::GameFeatures::ToString(Depends.Value), *DependsRefCount.ToString());
	}
}

/** From the RefCounts return the lowest GFP state required by a GFP we are tracking */
bool FGameFeatureStateHandleReferenceController::GetMinimumRequiredStateForGameFeaturePlugin(const FString& GameFeaturePluginURL, EGameFeaturePluginState& OutPluginState)
{
	const FGameFeatureStateRefCount* RefCount = Internal->GFPReferenceCount.Find(GameFeaturePluginURL);
	if (RefCount)
	{
		return RefCount->GetHighestRefCountDestPluginState(OutPluginState);
	}

	return false;
}

bool FGameFeatureStateHandleReferenceController::GetDowngradedTargetState(const FString& PluginURL, EGameFeaturePluginState& OutTransitionState) const
{
	const FGameFeatureStateRefCount* RefCount = Internal->GFPReferenceCount.Find(PluginURL);
	if (!RefCount)
	{
		OutTransitionState = EGameFeaturePluginState::Uninitialized;
		return false; // possibly log a warning/error here as its not good
	}

	UGameFeaturesSubsystem& GameFeatures = UGameFeaturesSubsystem::Get();

	if (RefCount->IsEmpty())
	{
		/* TODO remove this
		 * a bit hacky to check if the plugin is a UEFN island from GetResolvedModuleFromPluginURL to check if the URL contains a VkResolvedModule
		 * if its a UEFN island we need to terminate this GFP. A work around until we can terminate all non-builtin GFPs
		 */
		bool bPluginURLIsUEFNIsland = false;
		UGameFeaturesSubsystem::ParsePluginURLOptions(PluginURL, { TEXTVIEW("VkResolvedModule") }, [&bPluginURLIsUEFNIsland](EGameFeatureURLOptions, FStringView, FStringView)
		{
			// we only get here if we have the option VkResolvedModule in our URL
			bPluginURLIsUEFNIsland = true;
		});

		if (bPluginURLIsUEFNIsland)
		{
			OutTransitionState = EGameFeaturePluginState::Uninitialized;
			return false;
		}

		/* TODO renable this
		 * We only know currently it is safe to terminate a GFP if its a UEFN island, otherwise we need to move them back to their default state
		 * this is only temp until we can fix all the GC leaks. Once we have a good handle on the GC fixes we can start termianting GFPs that are not builtin
		if (!GameFeatures.WasGameFeaturePluginLoadedAsBuiltIn(PluginURL))
		{
			OutTransitionState = EGameFeaturePluginState::Uninitialized;
			return false;
		}
		*/

		FGameFeaturePluginDetails PluginDetails;
		if (GameFeatures.GetGameFeaturePluginDetails(PluginURL, PluginDetails))
		{
			OutTransitionState = UGameFeaturesSubsystem::ConvertInitialFeatureStateToTargetState(PluginDetails.BuiltInAutoState);
			UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("   depends '%s' has no references left and was a builtin -> (%s)"), *GetPluginNameFromURL(PluginURL), *UE::GameFeatures::ToString(OutTransitionState));

			return true;
		}
	}
	else if (RefCount->GetHighestRefCountDestPluginState(OutTransitionState))
	{
		UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("  depends '%s' downgrading to -> (%s)"), *GetPluginNameFromURL(PluginURL), *UE::GameFeatures::ToString(OutTransitionState));
		return true;
	}

	return false;
}

/** Removes from a list of GFPs their StateHandle (GUID) associated with a RefCount. Once remove ensure the GFP gets downgraded if needed to the next highest PluginState in the RefCount
*   - Iterate over the GFPs to remove references:
*     - For each one, remove the StateHandle (GUID) for that RefCount
*     - If downgrading is required, collect those GFPs to be downgrade
*       - Downgrading is only done with the HighestPluginState for the RefCount has changed (ie. lowered), or there are no more references left
*   - From the plugins needing to be downgraded, do a topological sort of them + reverse them so we always remove the top most GFPs first
*     - This ensures we do not downgrade a GFP before downgrading its parent
*   - Go through the sorted GFPs, and change their state to the desired state based on the ref count
*   - If no ref count is left, we use the AutoState, or if not a builtin plugin. Terminate
*/
void FGameFeatureStateHandleReferenceController::RemoveReferences(const FGameFeatureStateHandle& StateHandle, const TArray<FString>& PluginsToRemoveRefences, TFunction<void(bool)> OnComplete)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(GameFeatureStateHandle_RemoveReferencesInternal);

	if (PluginsToRemoveRefences.IsEmpty())
	{
		OnComplete(true);
		return;
	}

	// Keep track of the plugins we need to downgrade, and leave the ones that are still at the correct ref count plugin state
	TSet<FString> PluginsToDowngrade;
	for (const FString& GameFeaturePluginURL : PluginsToRemoveRefences)
	{
		FGameFeatureStateRefCount* RefCount = Internal->GFPReferenceCount.Find(GameFeaturePluginURL);
		UE_LOG(LogGameFeatureStateHandle, VeryVerbose, TEXT("Decrementing '%s' with Before decrement %s"), *GameFeaturePluginURL, RefCount ? *RefCount->ToString() : TEXT("<error>"));

		if (RefCount && RefCount->RemoveRefAndRequiresDowngrading(StateHandle))
		{
			PluginsToDowngrade.Add(GameFeaturePluginURL);
		}
	}

	if (PluginsToDowngrade.IsEmpty())
	{
		UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("Removing References and Downgrading %i/%i GFPs that was owned from '%s'"), PluginsToDowngrade.Num(), PluginsToRemoveRefences.Num(), *StateHandle.ToString());
	}
	else
	{
		UE_LOG(LogGameFeatureStateHandle, Display, TEXT("Removing References and Downgrading %i/%i GFPs that was owned from '%s'"), PluginsToDowngrade.Num(), PluginsToRemoveRefences.Num(), *StateHandle.ToString());
	}

	// return early if we have no downgrades to do
	if (PluginsToDowngrade.IsEmpty())
	{
		OnComplete(true);
		return;
	}

	TArray<TSharedRef<IPlugin>> Dependencies;
	auto GetPluginDependencies =
		[&Dependencies](TSharedRef<IPlugin> CurrentPlugin)
	{
		IPluginManager& PluginManager = IPluginManager::Get();
		Dependencies.Reset();

		const FPluginDescriptor& Desc = CurrentPlugin->GetDescriptor();
		for (const FPluginReferenceDescriptor& Dependency : Desc.Plugins)
		{
			if (Dependency.bEnabled)
			{
				if (TSharedPtr<IPlugin> FoundPlugin = PluginManager.FindEnabledPlugin(Dependency.Name))
				{
					Dependencies.Add(FoundPlugin.ToSharedRef());
				}
			}
		}
		return Dependencies;
	};

	UGameFeaturesSubsystem& GameFeatures = UGameFeaturesSubsystem::Get();

	TArray<TSharedRef<IPlugin>> TopologicallySortedPlugins;
	for (const FString& PluginURLToDowngrade : PluginsToDowngrade)
	{
		TSharedPtr<IPlugin> PluginShrPtr = IPluginManager::Get().FindPlugin(GetPluginNameFromURL(PluginURLToDowngrade));
		if (PluginShrPtr.IsValid())
		{
			TopologicallySortedPlugins.Add(PluginShrPtr.ToSharedRef());
		}
		else
		{
			UE_LOG(LogGameFeatureStateHandle, Warning, TEXT("Failed to find '%s' in our PluginManager and cannot determine its topological order. Will lose track of this GFP"), *GetPluginNameFromURL(PluginURLToDowngrade));
		}
	}

	// We are unloading here, and need to make sure we do a topological sort to ensure we have a proper order in which our dependencies are first
	// then reverse it so that when we change the state of our GFPs we are not going to be unloading a GFP that another GFP depends on
	Algo::TopologicalSort(TopologicallySortedPlugins, GetPluginDependencies);
	Algo::Reverse(TopologicallySortedPlugins);

	struct FContext
	{
		FContext(TFunction<void(bool)> InOnComplete)
			: OnComplete(MoveTemp(InOnComplete))
		{
		}

		~FContext()
		{
			OnComplete(!bError);
		}

		bool bError = false;
		TFunction<void(bool)> OnComplete;
	};

	TSharedRef Context = MakeShared<FContext>(MoveTemp(OnComplete));

	// The callback will increase the ref count the context for each call to this, and the last call will trigger the ~FContext to trigger the OnComplete stage. 
	FGameFeaturePluginLoadComplete ChangeStateCallback = FGameFeaturePluginLoadComplete::CreateLambda([Context](const UE::GameFeatures::FResult& Result)
	{
		if (Result.HasError())
		{
			// possibly propagate an error, or if multiple errors happen what next?
			Context->bError = true;
		}
	});

	UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("Downgrading %i references in reverse topological order"), TopologicallySortedPlugins.Num());
	for (const TSharedRef<IPlugin>& PluginToDowngrade : TopologicallySortedPlugins)
	{
		FString PluginURL;
		if (GameFeatures.GetPluginURLByName(PluginToDowngrade->GetName(), PluginURL))
		{
			const FGameFeatureStateRefCount* RefCount = Internal->GFPReferenceCount.Find(PluginURL);

			if (RefCount)
			{
				EGameFeaturePluginState TransitionState;
				if (GetDowngradedTargetState(PluginURL, TransitionState))
				{
					EGameFeatureTargetState TargetState;
					if (PluginStateToTargetState(TransitionState, TargetState))
					{
						if (TargetState == EGameFeatureTargetState::Installed && StateHandle.KeepRegistered())
						{
							TargetState = EGameFeatureTargetState::Registered;
						}

						const bool bKeepRegistered = true;
						switch (TargetState) {
						case EGameFeatureTargetState::Active:
							// Do nothing, we accept to be in all states, do not reactivate back
							break;
						case EGameFeatureTargetState::Loaded:
							// Go to [Terminal, Loaded]
							GameFeatures.DeactivateGameFeaturePlugin(PluginURL, ChangeStateCallback);
							break;
						case EGameFeatureTargetState::Registered:
							// Go to [Terminal, Registered]
							GameFeatures.UnloadGameFeaturePlugin(PluginURL, ChangeStateCallback, bKeepRegistered);
							break;
						case EGameFeatureTargetState::Installed:
							// Go to [Terminal, Installed]
							GameFeatures.UnloadGameFeaturePlugin(PluginURL, ChangeStateCallback, !bKeepRegistered);
							break;
						default:
							break;
						}
					}
					else
					{
						UE_LOG(LogGameFeatureStateHandle, Error, TEXT("  failed to convert PluginState (%s) to TargetState, unsure what state downgrade plugin '%s'"), *UE::GameFeatures::ToString(TransitionState), *GetPluginNameFromURL(PluginURL));
					}
				}
				else
				{
					// TODO do we need to uninstall, install handles or is terminate just fine as it will transition through Uninstall
					UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("  depends '%s' has no references left and was not builtin or was a UEFN island -> (Terminating)"), *GetPluginNameFromURL(PluginURL));
					GameFeatures.TerminateGameFeaturePlugin(PluginURL, ChangeStateCallback);
				}
			}
			else
			{
				UE_LOG(LogGameFeatureStateHandle, Error, TEXT("  depends '%s' was not in our ref count system, which should not be possible"), *GetPluginNameFromURL(PluginURL));
			}
		}
		else
		{
			UE_LOG(LogGameFeatureStateHandle, Warning, TEXT("  unable to find URL for Plugin '%s', which should not be possible"), *PluginToDowngrade->GetName());
		}
	}
}

/** For all these functions, Register, Load, and Activate override the GameFeaturesSubsytem one to simply do for now:
*   - Add a ref count on the plugin(s) being loaded, which will chase all the depends and ref count those to StateHandle passed in
*   - Once these callbacks are called that these operations are done, refresh our StateHandles PluginState as our depends mave have shifted from the original PluginState found during collecting of the depends
*/
void FGameFeatureStateHandleReferenceController::LoadAndActivateGameFeaturePlugin(const FGameFeatureStateHandle& StateHandle, const FString& PluginURL, const FGameFeatureProtocolOptions& ProtocolOptions, const UGameFeatureStateHandleLoadComplete& CompleteDelegate)
{
	UGameFeaturesSubsystem::Get().LoadAndActivateGameFeaturePlugin(PluginURL, ProtocolOptions, FGameFeaturePluginLoadComplete::CreateLambda([this, PluginURL, CompleteDelegate, StateHandle](const UE::GameFeatures::FResult& Result)
	{
		if (IsLifetimeControlEnabled())
		{
			AddOrUpdateReference(StateHandle, PluginURL, EGameFeaturePluginState::Active);
		}

		CompleteDelegate.ExecuteIfBound(Result);
	}));
}

void FGameFeatureStateHandleReferenceController::LoadAndActivateGameFeaturePlugin(const FGameFeatureStateHandle& StateHandle, const TArray<FString>& PluginURLs, const FGameFeatureProtocolOptions& ProtocolOptions, const UMultipleGameFeatureStateHandleLoadComplete& CompleteDelegate)
{
	UGameFeaturesSubsystem::Get().LoadAndActivateGameFeaturePlugin(PluginURLs, ProtocolOptions, FBuiltInGameFeaturePluginsLoaded::CreateLambda([this, PluginURLs, CompleteDelegate, StateHandle](const TMap<FString, UE::GameFeatures::FResult>& Results)
	{
		if (IsLifetimeControlEnabled())
		{
			for (const FString& PluginURL : PluginURLs)
			{
				AddOrUpdateReference(StateHandle, PluginURL, EGameFeaturePluginState::Active);
			}
		}

		CompleteDelegate.ExecuteIfBound(Results);
	}));
}

void FGameFeatureStateHandleReferenceController::LoadGameFeaturePlugin(const FGameFeatureStateHandle& StateHandle, const FString& PluginURL, const FGameFeatureProtocolOptions& ProtocolOptions, const UGameFeatureStateHandleLoadComplete& CompleteDelegate)
{
	UGameFeaturesSubsystem::Get().LoadGameFeaturePlugin(PluginURL, ProtocolOptions, FGameFeaturePluginLoadComplete::CreateLambda([this, PluginURL, CompleteDelegate, StateHandle](const UE::GameFeatures::FResult& Result)
	{
		if (IsLifetimeControlEnabled())
		{
			AddOrUpdateReference(StateHandle, PluginURL, EGameFeaturePluginState::Loaded);
		}

		CompleteDelegate.ExecuteIfBound(Result);
	}));
}

void FGameFeatureStateHandleReferenceController::LoadGameFeaturePlugin(const FGameFeatureStateHandle& StateHandle, const TArray<FString>& PluginURLs, const FGameFeatureProtocolOptions& ProtocolOptions, const UMultipleGameFeatureStateHandleLoadComplete& CompleteDelegate)
{
	UGameFeaturesSubsystem::Get().LoadGameFeaturePlugin(PluginURLs, ProtocolOptions, FBuiltInGameFeaturePluginsLoaded::CreateLambda([this, PluginURLs, CompleteDelegate, StateHandle](const TMap<FString, UE::GameFeatures::FResult>& Results)
	{
		if (IsLifetimeControlEnabled())
		{
			for (const FString& PluginURL : PluginURLs)
			{
				AddOrUpdateReference(StateHandle, PluginURL, EGameFeaturePluginState::Loaded);
			}
		}

		CompleteDelegate.ExecuteIfBound(Results);
	}));
}

void FGameFeatureStateHandleReferenceController::RegisterGameFeaturePlugin(const FGameFeatureStateHandle& StateHandle, const FString& PluginURL, const FGameFeatureProtocolOptions& ProtocolOptions, const UGameFeatureStateHandleLoadComplete& CompleteDelegate)
{
	UGameFeaturesSubsystem::Get().RegisterGameFeaturePlugin(PluginURL, ProtocolOptions, FGameFeaturePluginLoadComplete::CreateLambda([this, PluginURL, CompleteDelegate, StateHandle](const UE::GameFeatures::FResult& Result)
	{
		if (IsLifetimeControlEnabled())
		{
			AddOrUpdateReference(StateHandle, PluginURL, EGameFeaturePluginState::Registered);
		}

		CompleteDelegate.ExecuteIfBound(Result);
	}));
}

void FGameFeatureStateHandleReferenceController::RegisterGameFeaturePlugin(const FGameFeatureStateHandle& StateHandle, const TArray<FString>& PluginURLs, const FGameFeatureProtocolOptions& ProtocolOptions, const UMultipleGameFeatureStateHandleLoadComplete& CompleteDelegate)
{
	UGameFeaturesSubsystem::Get().RegisterGameFeaturePlugin(PluginURLs, ProtocolOptions, FBuiltInGameFeaturePluginsLoaded::CreateLambda([this, PluginURLs, CompleteDelegate, StateHandle](const TMap<FString, UE::GameFeatures::FResult>& Results)
	{
		if (IsLifetimeControlEnabled())
		{
			for (const FString& PluginURL : PluginURLs)
			{
				AddOrUpdateReference(StateHandle, PluginURL, EGameFeaturePluginState::Registered);
			}
		}

		CompleteDelegate.ExecuteIfBound(Results);
	}));
}

void FGameFeatureStateHandleReferenceController::ResetGameFeatureStateHandle(const FGameFeatureStateHandle& StateHandle, TFunction<void(bool)> OnComplete)
{
	if (!IsLifetimeControlEnabled())
	{
		OnComplete(true);
		return;
	}

	{
		FScopeLock Lock(&Internal->StateHandlesLock);
		if (FGameFeatureStateHandleInternal* InternalHandle = Internal->StateHandles.Find(StateHandle))
		{
			if (IsEngineExitRequested())
			{
				UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("Requesting a reset but the Engine is Exiting. This should have likely been done before we existed the Engine. StateHandle Owner '%s'"), *StateHandle.ToString());
			}
			else
			{
				RemoveReferences(StateHandle, InternalHandle->GetPlugins(), OnComplete);
			}

			InternalHandle->Empty();
		}
	}
}

void FGameFeatureStateHandleReferenceController::ResetSingleGameFeatureStateHandle(const FGameFeatureStateHandle& StateHandle, const FString& PluginURL, TFunction<void(bool)> OnComplete)
{
	if (!IsLifetimeControlEnabled())
	{
		OnComplete(true);
		return;
	}

	{
		FScopeLock Lock(&Internal->StateHandlesLock);
		if (FGameFeatureStateHandleInternal* InternalHandle = Internal->StateHandles.Find(StateHandle))
		{
			if (IsEngineExitRequested())
			{
				UE_LOG(LogGameFeatureStateHandle, Verbose, TEXT("Requesting a reset on %s but the Engine is Exiting. This should have likely been done before we existed the Engine. StateHandle Owner '%s'"), *PluginURL, *StateHandle.ToString());
			}
			else
			{
				RemoveReferences(StateHandle, TArray<FString>{ PluginURL }, OnComplete);
			}

			InternalHandle->Remove(PluginURL);
		}
	}
}

void FGameFeatureStateHandleReferenceControllerInternal::ListGameFeatureStateHandles(const TArray<FString>& Args, UWorld* World, FOutputDevice& Ar)
{
	FScopeLock Lock(&StateHandlesLock);

	Ar.Logf(TEXT("ListGameFeatureStateHandles StateHandles (Num=%i)"), StateHandles.Num());
	for (const TPair<FGameFeatureStateHandle, FGameFeatureStateHandleInternal>& InternalStateHandle : StateHandles)
	{
		Ar.Logf(TEXT("  %s %s"), *InternalStateHandle.Key.ToString(), *InternalStateHandle.Value.ToString());
	}

	Ar.Logf(TEXT("RefCounts (Num=%i)"), GFPReferenceCount.Num());
	for (const TPair<FString, FGameFeatureStateRefCount>& RefCount : GFPReferenceCount)
	{
		Ar.Logf(TEXT("  %s [%s]"), *GetPluginNameFromURL(RefCount.Key), *RefCount.Value.ToString());
	}
}
