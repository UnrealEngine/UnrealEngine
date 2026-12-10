// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityDataLayersSubsystem.h"

#include "AutoRTFM.h"
#include "EntityDataLayersLog.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/VersePath.h"
#include "SimulationEntity.h"
#include "Streaming/EntityStreamingFilters.h"
#include "UObject/UObjectHash.h"
#include "VerseVM/VVMVerseClass.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityDataLayersSubsystem)

DEFINE_LOG_CATEGORY(LogEntityDataLayers);

int64 UEntityDataLayersSubsystem::Epoch = 0;
TWeakObjectPtr<UEntityDataLayersSubsystem> UEntityDataLayersSubsystem::Active;

namespace UE::EntityDataLayers
{
	// Off by default: the module ships with EntityFramework, and the prototype runtime must do nothing in a project that
	// did not ask for it.
	static bool GEnabled = false;
	static FAutoConsoleVariableRef CVarEnabled(TEXT("SceneGraph.DataLayers.Enabled"), GEnabled,
		TEXT("Run the Scene Graph data layers prototype runtime in every world but a client's. Read at world begin play."));

	static const TCHAR* StateName(Edata_layer_state State)
	{
		switch (State)
		{
		case Edata_layer_state::Unloaded: return TEXT("Unloaded");
		case Edata_layer_state::Loaded: return TEXT("Loaded");
		case Edata_layer_state::Activated: return TEXT("Activated");
		}
		return TEXT("?");
	}

	// Full Verse path of a class ("/UnrealEngine.com/Plugin/name"), empty for non-Verse classes.
	static FString VersePathOf(const UClass* Class)
	{
		if (!Class)
		{
			return FString();
		}
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		UE::Core::FVersePath VersePath = Class->GetVersePath();
		PRAGMA_ENABLE_DEPRECATION_WARNINGS
		return VersePath ? FString(VersePath.ToString()) : FString();
	}

	// Short, stable display name of a class: the last segment of its Verse path, else the UClass name without _C.
	static FString ShortClassName(const UClass* Class)
	{
		if (!Class)
		{
			return TEXT("None");
		}
		FString Path = VersePathOf(Class);
		if (!Path.IsEmpty())
		{
			int32 Slash = INDEX_NONE;
			return Path.FindLastChar(TEXT('/'), Slash) ? Path.Mid(Slash + 1) : Path;
		}
		FString Name = Class->GetName();
		Name.RemoveFromEnd(TEXT("_C"));
		return Name;
	}

	// What a layer state means for the streaming cells that name the layer as their filter.
	static EEntityStreamingFilterState FilterStateOf(Edata_layer_state State)
	{
		switch (State)
		{
		case Edata_layer_state::Loaded: return EEntityStreamingFilterState::LoadOnly;
		case Edata_layer_state::Activated: return EEntityStreamingFilterState::Included;
		default: return EEntityStreamingFilterState::Excluded;
		}
	}

	static bool IsUsableClass(const UClass* Class)
	{
		return Class
			&& !Class->HasAnyClassFlags(CLASS_NewerVersionExists | CLASS_Deprecated)
			&& !Class->GetName().StartsWith(TEXT("SKEL_"))
			&& !Class->GetName().StartsWith(TEXT("REINST_"))
			&& !Class->GetName().StartsWith(TEXT("TRASH_"));
	}
}

using namespace UE::EntityDataLayers;

UEntityDataLayersSubsystem* UEntityDataLayersSubsystem::GetActive()
{
	return Active.Get();
}

static FAutoConsoleCommand CmdSetDataLayerState(TEXT("SceneGraph.DataLayers.SetState"),
	TEXT("Manual testing: SceneGraph.DataLayers.SetState <gameplay layer short name or Verse path> <Unloaded|Loaded|Activated>. With no argument, logs the state of every layer."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		if (UEntityDataLayersSubsystem* Subsystem = UEntityDataLayersSubsystem::GetActive())
		{
			Subsystem->ConsoleSetState(Args);
		}
		else
		{
			UE_LOGF(LogEntityDataLayers, Warning, "SceneGraph.DataLayers.SetState: no active data layer runtime (needs SceneGraph.DataLayers.Enabled 1 before play; a client world never runs it)");
		}
	}));

void UEntityDataLayersSubsystem::ConsoleSetState(const TArray<FString>& Args)
{
	if (Args.Num() < 2)
	{
		for (UClass* Class : LayerClasses)
		{
			UE_LOGF(LogEntityDataLayers, Log, "layer state: layer=%ls state=%ls gameplay=%d", *ShortClassName(Class), StateName(GetState(Class)), Class->IsChildOf(verse::gameplay_data_layer::StaticClass()) ? 1 : 0);
		}
		return;
	}
	UClass* LayerClass = FindLayerClass(Args[0]);
	if (!LayerClass || !LayerClass->IsChildOf(verse::gameplay_data_layer::StaticClass()))
	{
		UE_LOGF(LogEntityDataLayers, Warning, "SceneGraph.DataLayers.SetState: '%ls' is not a gameplay data layer", *Args[0]);
		return;
	}
	Edata_layer_state NewState;
	if (Args[1].Equals(TEXT("Activated"), ESearchCase::IgnoreCase))
	{
		NewState = Edata_layer_state::Activated;
	}
	else if (Args[1].Equals(TEXT("Loaded"), ESearchCase::IgnoreCase))
	{
		NewState = Edata_layer_state::Loaded;
	}
	else if (Args[1].Equals(TEXT("Unloaded"), ESearchCase::IgnoreCase))
	{
		NewState = Edata_layer_state::Unloaded;
	}
	else
	{
		UE_LOGF(LogEntityDataLayers, Warning, "SceneGraph.DataLayers.SetState: unknown state '%ls' (Unloaded, Loaded, Activated)", *Args[1]);
		return;
	}
	SetGameplayState(LayerClass, NewState);
}

bool UEntityDataLayersSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UEntityDataLayersSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	if (!GEnabled)
	{
		return;
	}

	// Data layers are decided where Verse runs with authority: a dedicated or listen server, and a standalone world, which
	// is its own server. A client waits for the server's decisions, which are not replicated yet.
	if (InWorld.GetNetMode() == NM_Client)
	{
		UE_LOGF(LogEntityDataLayers, Log, "runtime: inactive in world %ls (a client world; data layers are decided by the server)", *InWorld.GetOutermost()->GetName());
		return;
	}

	bActive = true;
	Active = this;
	DiscoverLayerClasses();
	SpawnRuntimeEntity();
	UE_LOGF(LogEntityDataLayers, Log, "runtime: started in world %ls with %d data layers", *InWorld.GetOutermost()->GetName(), LayerClasses.Num());
}

void UEntityDataLayersSubsystem::Deinitialize()
{
	if (Active.Get() == this)
	{
		Active.Reset();
	}
	Super::Deinitialize();
}

void UEntityDataLayersSubsystem::DiscoverLayerClasses()
{
	// Layer classes can appear after the world started, when the package that defines them is loaded (with a streamed
	// level whose cells name them, for one).
	TArray<UClass*> DerivedClasses;
	UE_AUTORTFM_OPEN
	{
		// A read of the class hierarchy, which takes locks: not something to run inside a transaction.
		GetDerivedClasses(verse::data_layer::StaticClass(), DerivedClasses, true);
	};

	// Only the new classes that can have an instance: a Verse class has to be <concrete> to be created without arguments.
	TArray<UClass*> NewClasses;
	for (UClass* Class : DerivedClasses)
	{
		const UVerseClass* VerseClass = Cast<UVerseClass>(Class);
		if (Class->HasAnyClassFlags(CLASS_Abstract) || !IsUsableClass(Class) || LayerClasses.Contains(Class) || (VerseClass && !VerseClass->IsConcrete()))
		{
			continue;
		}
		NewClasses.Add(Class);
	}

	// Sorted by name, so the layers are created and logged in the same order every run.
	NewClasses.Sort([](const UClass& A, const UClass& B) { return ShortClassName(&A) < ShortClassName(&B); });
	for (UClass* Class : NewClasses)
	{
		LayerClasses.Add(Class);
		verse::data_layer* Instance = NewObject<verse::data_layer>(this, Class, NAME_None, RF_Transient);
		LayerInstances.Add(Instance);

		// A gameplay layer starts in its declared InitialState (Unloaded by default). Other layers start Unloaded and
		// report their computed state on their first watcher evaluation (after every gameplay layer is seeded here).
		Edata_layer_state InitialState = Edata_layer_state::Unloaded;
		if (const verse::gameplay_data_layer* GameplayLayer = Cast<verse::gameplay_data_layer>(Instance))
		{
			InitialState = GameplayLayer->GetInitialState();
		}
		States.Add(Class, InitialState);
		PushFilterState(Class, InitialState);
		if (InitialState != Edata_layer_state::Unloaded)
		{
			++Epoch;
		}
		const TCHAR* Kind = Class->IsChildOf(verse::gameplay_data_layer::StaticClass()) ? TEXT("gameplay")
			: Class->IsChildOf(verse::any_data_layer::StaticClass()) ? TEXT("any")
			: Class->IsChildOf(verse::all_data_layer::StaticClass()) ? TEXT("all") : TEXT("computed");
		UE_LOGF(LogEntityDataLayers, Log, "layer class: %ls kind=%ls path=%ls initial=%ls", *ShortClassName(Class), Kind, *Class->GetPathName(), StateName(InitialState));
	}
}

void UEntityDataLayersSubsystem::PushFilterState(UClass* LayerClass, Edata_layer_state State)
{
	// The Verse functions that change a layer state are <transacts>: they can run in a transaction that fails. What
	// this runtime keeps (States, Epoch) is then rolled back with the transaction; the filter state of entity
	// streaming is not transactional (a lock, a table shared with the streaming task), so it is only set on commit.
	// Outside a transaction, this runs right away.
	const TWeakObjectPtr<const UWorld> World = GetWorld();
	const TWeakObjectPtr<const UClass> Class = LayerClass;
	const EEntityStreamingFilterState FilterState = FilterStateOf(State);
	UE_AUTORTFM_ONCOMMIT(World, Class, FilterState)
	{
		UE::EntityStreaming::SetFilterState(World.Get(), Class.Get(), FilterState);
	};
}

UClass* UEntityDataLayersSubsystem::FindLayerClass(const FString& LayerName) const
{
	for (UClass* Class : LayerClasses)
	{
		if (VersePathOf(Class) == LayerName || ShortClassName(Class) == LayerName)
		{
			return Class;
		}
	}
	return nullptr;
}

void UEntityDataLayersSubsystem::SpawnRuntimeEntity()
{
	// One hidden entity under the simulation entity runs the Verse side: one watcher per layer instance.
	verse::simulation_entity* SimEntity = ASimulationEntity::GetRootSimulationEntity(GetWorld());
	if (!SimEntity)
	{
		UE_LOGF(LogEntityDataLayers, Error, "runtime: no simulation entity; layer behaviors will not run");
		return;
	}

	verse::entity* RuntimeEntity = NewObject<verse::entity>(SimEntity, TEXT("EntityDataLayersRuntime"), RF_Transient);
	RuntimeEntity->AddComponentsNative({ TNotNull<verse::component*>(NewObject<verse::data_layer_runtime_component>(RuntimeEntity, NAME_None, RF_Transient)) });
	SimEntity->AddEntitiesNative({ TNotNull<verse::entity*>(RuntimeEntity) });
}

TArray<TNonNullPtr<verse::data_layer>> UEntityDataLayersSubsystem::TakeNewLayerInstances()
{
	// Called every frame by the Verse runtime component: looking for new layer classes that often is not needed.
	double Now = 0.0;
	UE_AUTORTFM_OPEN
	{
		Now = FPlatformTime::Seconds();
	};
	if (Now - LastDiscoverTime >= 1.0)
	{
		LastDiscoverTime = Now;
		DiscoverLayerClasses();
	}

	TArray<TNonNullPtr<verse::data_layer>> Result;
	for (UObject* Instance : LayerInstances)
	{
		if (!HandedOut.Contains(Instance))
		{
			HandedOut.Add(Instance);
			Result.Add(TNonNullPtr<verse::data_layer>(CastChecked<verse::data_layer>(Instance)));
		}
	}
	return Result;
}

Edata_layer_state UEntityDataLayersSubsystem::GetState(const UClass* LayerClass) const
{
	const Edata_layer_state* State = States.Find(LayerClass);
	return State ? *State : Edata_layer_state::Unloaded;
}

bool UEntityDataLayersSubsystem::ReportInstanceState(UObject* Instance, Edata_layer_state NewState)
{
	if (!bActive || !Instance || !LayerInstances.Contains(Instance))
	{
		return false; // Not an instance of this runtime: the watcher stops.
	}
	ReportState(Instance->GetClass(), NewState, TEXT("GetState"));
	return true;
}

void UEntityDataLayersSubsystem::SetGameplayState(UClass* LayerClass, Edata_layer_state NewState)
{
	ReportState(LayerClass, NewState, TEXT("SetDataLayerState"));
}

void UEntityDataLayersSubsystem::ReportState(UClass* LayerClass, Edata_layer_state NewState, const TCHAR* Source)
{
	if (!bActive || !LayerClass)
	{
		return;
	}

	// Only the layers of this runtime have a state: discovering a layer resets it to Unloaded, so a state set before
	// that would be lost, and LayerClasses is what keeps the classes States is keyed by alive.
	if (!LayerClasses.Contains(LayerClass))
	{
		DiscoverLayerClasses();
		if (!LayerClasses.Contains(LayerClass))
		{
			UE_LOGF(LogEntityDataLayers, Warning, "layer change ignored: '%ls' is not a data layer this runtime can create (source=%ls)", *ShortClassName(LayerClass), Source);
			return;
		}
	}

	const Edata_layer_state OldState = GetState(LayerClass);
	if (OldState == NewState)
	{
		return;
	}
	States.Add(LayerClass, NewState);
	PushFilterState(LayerClass, NewState);
	++Epoch;
	UE_LOGF(LogEntityDataLayers, Log, "layer change: layer=%ls %ls -> %ls source=%ls", *ShortClassName(LayerClass), StateName(OldState), StateName(NewState), Source);
}

// ---- Verse native functions (EntityDataLayers.native.verse) ----

namespace verse::EntityDataLayers
{
	void SetDataLayerState(verse::concrete_subtype<verse::gameplay_data_layer> Layer, Edata_layer_state State)
	{
		if (UEntityDataLayersSubsystem* Runtime = UEntityDataLayersSubsystem::GetActive())
		{
			Runtime->SetGameplayState(const_cast<UClass*>(Layer.AsUEClassChecked()), State);
		}
	}

	Edata_layer_state GetDataLayerState(verse::subtype<verse::data_layer> Layer)
	{
		const UEntityDataLayersSubsystem* Runtime = UEntityDataLayersSubsystem::GetActive();
		return Runtime ? Runtime->GetState(Layer.AsUEClassChecked()) : Edata_layer_state::Unloaded;
	}

	Edata_layer_state GetGameplayDataLayerState(TNonNullPtr<verse::gameplay_data_layer> Layer)
	{
		const UEntityDataLayersSubsystem* Runtime = UEntityDataLayersSubsystem::GetActive();
		return Runtime ? Runtime->GetState(Layer->GetClass()) : Edata_layer_state::Unloaded;
	}

	int64 GetDataLayerEpoch()
	{
		return UEntityDataLayersSubsystem::GetEpoch();
	}

	Edata_layer_state GetMaxDataLayerState(TArray<verse::subtype<verse::data_layer>> const& Layers)
	{
		Edata_layer_state Result = Edata_layer_state::Unloaded;
		if (const UEntityDataLayersSubsystem* Runtime = UEntityDataLayersSubsystem::GetActive())
		{
			for (const verse::subtype<verse::data_layer>& Layer : Layers)
			{
				const Edata_layer_state State = Runtime->GetState(Layer.AsUEClassChecked());
				Result = uint8(State) > uint8(Result) ? State : Result;
			}
		}
		return Result;
	}

	Edata_layer_state GetMinDataLayerState(TArray<verse::subtype<verse::data_layer>> const& Layers)
	{
		const UEntityDataLayersSubsystem* Runtime = UEntityDataLayersSubsystem::GetActive();
		if (!Runtime || Layers.IsEmpty())
		{
			return Edata_layer_state::Unloaded;
		}
		Edata_layer_state Result = Edata_layer_state::Activated;
		for (const verse::subtype<verse::data_layer>& Layer : Layers)
		{
			const Edata_layer_state State = Runtime->GetState(Layer.AsUEClassChecked());
			Result = uint8(State) < uint8(Result) ? State : Result;
		}
		return Result;
	}

	TArray<TNonNullPtr<verse::data_layer>> TakeNewDataLayerInstances()
	{
		UEntityDataLayersSubsystem* Runtime = UEntityDataLayersSubsystem::GetActive();
		return Runtime ? Runtime->TakeNewLayerInstances() : TArray<TNonNullPtr<verse::data_layer>>();
	}

	TOptional<EVerseTrue> ReportDataLayerState(TNonNullPtr<verse::data_layer> Layer, Edata_layer_state State)
	{
		UEntityDataLayersSubsystem* Runtime = UEntityDataLayersSubsystem::GetActive();
		if (Runtime && Runtime->ReportInstanceState(Layer.Get(), State))
		{
			return EVerseTrue();
		}
		return {};
	}
}
