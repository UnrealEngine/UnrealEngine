// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Components/SceneComponent.h"
#include "GameplayTagContainer.h"
#include "NiagaraDataChannel.h"
#include "NiagaraDataChannelAccessContext.h"
#include "NiagaraDataChannelAccessContextImpl.h"
#include "NiagaraDataChannelAsset.h"
#include "NiagaraComponent.h"
#include "NiagaraDataChannelCommon.h"
#include "NiagaraDataChannelData.h"
#include "NiagaraDataChannelGameData.h"
#include "NiagaraDataChannelDebugUtilities.h"
#include "NiagaraDataChannelHandler.h"
#include "NiagaraDataChannelPublishRequest.h"
#include "NiagaraDataChannelVariable.h"
#include "NiagaraDataChannel_GameplayBurst.h"
#include "NiagaraDataChannel_Islands.h"
#include "NiagaraRuntimeTestWorld.h"
#include "NiagaraSystem.h"
#include "NiagaraWorldManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"

namespace NiagaraDataChannelRoutingTestsLocal
{
	using UE::Niagara::RuntimeTest::FNiagaraRuntimeTestWorld;

	/**
	 * Builds a transient data channel asset holding a channel of the given class with one float variable. The channel's
	 * variables and the asset's channel are private or protected UPROPERTYs, so they are set through reflection;
	 * PostEditChange then rebuilds the channel layout as an editor edit would.
	 */
	template<typename TChannel>
	static TChannel* MakeChannel(TStrongObjectPtr<UNiagaraDataChannelAsset>& OutAsset, TFunctionRef<void(TChannel&)> Configure)
	{
		UNiagaraDataChannelAsset* Asset = NewObject<UNiagaraDataChannelAsset>(GetTransientPackage(), NAME_None, RF_Transient);
		OutAsset.Reset(Asset);
		TChannel* Channel = NewObject<TChannel>(Asset, NAME_None, RF_Transient);

		FArrayProperty* VariablesProperty = FindFProperty<FArrayProperty>(UNiagaraDataChannel::StaticClass(), TEXT("ChannelVariables"));
		FObjectPropertyBase* ChannelProperty = FindFProperty<FObjectPropertyBase>(UNiagaraDataChannelAsset::StaticClass(), TEXT("DataChannel"));
		if (VariablesProperty == nullptr || ChannelProperty == nullptr)
		{
			return nullptr;
		}
		TArray<FNiagaraDataChannelVariable>& Variables = *VariablesProperty->ContainerPtrToValuePtr<TArray<FNiagaraDataChannelVariable>>(Channel);
		FNiagaraDataChannelVariable& Variable = Variables.AddDefaulted_GetRef();
		static_cast<FNiagaraVariableBase&>(Variable) = FNiagaraVariableBase(FNiagaraTypeDefinition::GetFloatDef(), TEXT("Value"));
		ChannelProperty->SetObjectPropertyValue(ChannelProperty->ContainerPtrToValuePtr<void>(Asset), Channel);

		Configure(*Channel);
		Channel->PostEditChange();
		return Channel;
	}

	static void SetIslandMode(UNiagaraDataChannel_Islands& Channel, ENiagraDataChannel_IslandMode Mode)
	{
		if (FEnumProperty* ModeProperty = FindFProperty<FEnumProperty>(UNiagaraDataChannel_Islands::StaticClass(), TEXT("Mode")))
		{
			*ModeProperty->ContainerPtrToValuePtr<ENiagraDataChannel_IslandMode>(&Channel) = Mode;
		}
	}

	static FNiagaraDataChannelDataPtr FindBurstData(UNiagaraDataChannelHandler& Handler, const UNiagaraDataChannel& Channel, const FVector& Location, ENiagaraResourceAccess Access)
	{
		FNDCAccessContextInst Context(Channel.GetAccessContextType());
		if (FNDCAccessContext_GameplayBurst* Burst = Context.Get<FNDCAccessContext_GameplayBurst>())
		{
			Burst->Location = Location;
			Burst->bOverrideLocation = true;
			return Handler.FindData(Context, Access);
		}
		return nullptr;
	}

	static FNiagaraDataChannelDataPtr FindIslandData(UNiagaraDataChannelHandler& Handler, const FVector& Location, ENiagaraResourceAccess Access)
	{
		return Handler.FindData(FNiagaraDataChannelSearchParameters(Location), Access);
	}

	// Default GameplayBurst cell size is 2500 units: these two points share a cell, the third is several cells away.
	static const FVector CellPointA(1100.0, 1100.0, 1100.0);
	static const FVector CellPointB(1400.0, 1300.0, 1200.0);
	static const FVector FarPoint(26100.0, 1100.0, 1100.0);
}

/**
 * Routing of data channel writes and reads by their search parameters (location, owner) into per-key and per-island data,
 * and the per-world handler lifecycle. Misrouted data shows up only as missing or misplaced effects, so these contracts are
 * asserted on the data objects the handlers return. Game-thread only, no simulation, so it needs no renderer.
 */
BEGIN_DEFINE_SPEC(FNiagaraDataChannelRoutingSpec, "Niagara.Runtime.DataChannels.Routing",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
	TStrongObjectPtr<UNiagaraDataChannelAsset> Asset;
END_DEFINE_SPEC(FNiagaraDataChannelRoutingSpec)

void FNiagaraDataChannelRoutingSpec::Define()
{
	using namespace NiagaraDataChannelRoutingTestsLocal;

	AfterEach([this]()
	{
		Asset.Reset();
	});

	It("GameplayBurst routes a write and a matching read to the same cell's data, and other cells to other data", [this]()
	{
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable LazyInit(TEXT("fx.Niagara.DataChannels.AllowLazyHandlerInit"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: lazy data channel initialization is available"), LazyInit.IsValid()))
		{
			return;
		}
		UNiagaraDataChannel_GameplayBurst* Channel = MakeChannel<UNiagaraDataChannel_GameplayBurst>(Asset, [](UNiagaraDataChannel_GameplayBurst&) {});
		if (!TestNotNull(TEXT("Fixture: the GameplayBurst channel is built"), Channel) || !TestTrue(TEXT("Fixture: the channel layout is valid"), Channel->IsValid()))
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraDataChannelHandler* Handler = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(TestWorld.GetWorldManager(), Channel);
		if (!TestNotNull(TEXT("Fixture: the world creates a handler for the channel"), Handler))
		{
			return;
		}

		const FNiagaraDataChannelDataPtr Written = FindBurstData(*Handler, *Channel, CellPointA, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr WrittenAgain = FindBurstData(*Handler, *Channel, CellPointA, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr ReadSameCell = FindBurstData(*Handler, *Channel, CellPointB, ENiagaraResourceAccess::ReadOnly);
		const FNiagaraDataChannelDataPtr WrittenFar = FindBurstData(*Handler, *Channel, FarPoint, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr ReadFar = FindBurstData(*Handler, *Channel, FarPoint, ENiagaraResourceAccess::ReadOnly);
		if (!TestTrue(TEXT("Every access finds data"), Written.IsValid() && WrittenAgain.IsValid() && ReadSameCell.IsValid() && WrittenFar.IsValid() && ReadFar.IsValid()))
		{
			return;
		}
		TestTrue(TEXT("Writes with the same location reuse one cell's data"), Written == WrittenAgain);
		TestTrue(TEXT("A read elsewhere in the same cell sees the written data"), ReadSameCell == Written);
		TestTrue(TEXT("A write in another cell lands in other data"), WrittenFar != Written);
		TestTrue(TEXT("A read in the other cell does not see the first cell's data"), ReadFar != Written);
		TestTrue(TEXT("A read in the other cell sees that cell's write"), ReadFar == WrittenFar);
	});

	It("Islands in AlignedStatic mode route accesses by the island that contains their location", [this]()
	{
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable LazyInit(TEXT("fx.Niagara.DataChannels.AllowLazyHandlerInit"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: lazy data channel initialization is available"), LazyInit.IsValid()))
		{
			return;
		}
		UNiagaraDataChannel_Islands* Channel = MakeChannel<UNiagaraDataChannel_Islands>(Asset, [](UNiagaraDataChannel_Islands& Islands)
		{
			SetIslandMode(Islands, ENiagraDataChannel_IslandMode::AlignedStatic);
		});
		if (!TestNotNull(TEXT("Fixture: the Islands channel is built"), Channel) || !TestTrue(TEXT("Fixture: the channel layout is valid"), Channel->IsValid())
			|| !TestTrue(TEXT("Fixture: the channel is in AlignedStatic mode"), Channel->GetMode() == ENiagraDataChannel_IslandMode::AlignedStatic))
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraDataChannelHandler* Handler = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(TestWorld.GetWorldManager(), Channel);
		if (!TestNotNull(TEXT("Fixture: the world creates a handler for the channel"), Handler))
		{
			return;
		}

		const FNiagaraDataChannelDataPtr Written = FindIslandData(*Handler, CellPointA, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr ReadNear = FindIslandData(*Handler, CellPointB, ENiagaraResourceAccess::ReadOnly);
		const FNiagaraDataChannelDataPtr WrittenFar = FindIslandData(*Handler, FarPoint, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr ReadFar = FindIslandData(*Handler, FarPoint + FVector(50.0), ENiagaraResourceAccess::ReadOnly);
		if (!TestTrue(TEXT("Every access finds data"), Written.IsValid() && ReadNear.IsValid() && WrittenFar.IsValid() && ReadFar.IsValid()))
		{
			return;
		}
		TestTrue(TEXT("A read inside the first island sees the written data"), ReadNear == Written);
		TestTrue(TEXT("A write outside the first island lands in another island"), WrittenFar != Written);
		TestTrue(TEXT("A read inside the second island sees that island's data"), ReadFar == WrittenFar);
	});

	It("Islands in Dynamic mode grow an island to take nearby writes and start a new island past the maximum extents", [this]()
	{
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable LazyInit(TEXT("fx.Niagara.DataChannels.AllowLazyHandlerInit"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: lazy data channel initialization is available"), LazyInit.IsValid()))
		{
			return;
		}
		UNiagaraDataChannel_Islands* Channel = MakeChannel<UNiagaraDataChannel_Islands>(Asset, [](UNiagaraDataChannel_Islands& Islands)
		{
			SetIslandMode(Islands, ENiagraDataChannel_IslandMode::Dynamic);
		});
		if (!TestNotNull(TEXT("Fixture: the Islands channel is built"), Channel) || !TestTrue(TEXT("Fixture: the channel layout is valid"), Channel->IsValid())
			|| !TestTrue(TEXT("Fixture: the channel is in Dynamic mode"), Channel->GetMode() == ENiagraDataChannel_IslandMode::Dynamic))
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraDataChannelHandler* Handler = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(TestWorld.GetWorldManager(), Channel);
		if (!TestNotNull(TEXT("Fixture: the world creates a handler for the channel"), Handler))
		{
			return;
		}

		// The default maximum island extents are 5000 units; a write 1500 units away fits by growing, one 25000 units away cannot.
		const FVector GrowPoint = CellPointA + FVector(1500.0, 0.0, 0.0);
		const FNiagaraDataChannelDataPtr First = FindIslandData(*Handler, CellPointA, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr Grown = FindIslandData(*Handler, GrowPoint, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr ReadGrown = FindIslandData(*Handler, GrowPoint, ENiagaraResourceAccess::ReadOnly);
		const FNiagaraDataChannelDataPtr Far = FindIslandData(*Handler, FarPoint, ENiagaraResourceAccess::WriteOnly);
		if (!TestTrue(TEXT("Every access finds data"), First.IsValid() && Grown.IsValid() && ReadGrown.IsValid() && Far.IsValid()))
		{
			return;
		}
		TestTrue(TEXT("A nearby write grows the existing island instead of starting a new one"), Grown == First);
		TestTrue(TEXT("A read at the grown location sees the island's data"), ReadGrown == First);
		TestTrue(TEXT("A write beyond the maximum extents starts another island"), Far != First);
	});

	It("Creates one handler per channel and world on first lookup, and a separate one for another world", [this]()
	{
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable LazyInit(TEXT("fx.Niagara.DataChannels.AllowLazyHandlerInit"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: lazy data channel initialization is available"), LazyInit.IsValid()))
		{
			return;
		}
		UNiagaraDataChannel_GameplayBurst* Channel = MakeChannel<UNiagaraDataChannel_GameplayBurst>(Asset, [](UNiagaraDataChannel_GameplayBurst&) {});
		if (!TestNotNull(TEXT("Fixture: the GameplayBurst channel is built"), Channel))
		{
			return;
		}
		FNiagaraRuntimeTestWorld WorldA(EWorldType::Game);
		FNiagaraRuntimeTestWorld WorldB(EWorldType::Game);
		UNiagaraDataChannelHandler* HandlerA = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(WorldA.GetWorldManager(), Channel);
		UNiagaraDataChannelHandler* HandlerAAgain = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(WorldA.GetWorldManager(), Channel);
		UNiagaraDataChannelHandler* HandlerB = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(WorldB.GetWorldManager(), Channel);
		if (!TestNotNull(TEXT("The first lookup creates a handler"), HandlerA) || !TestNotNull(TEXT("Another world creates its own handler"), HandlerB))
		{
			return;
		}
		TestTrue(TEXT("A second lookup in the same world returns the same handler"), HandlerA == HandlerAAgain);
		TestTrue(TEXT("Another world gets a different handler"), HandlerA != HandlerB);
		TestTrue(TEXT("The handler is of the channel's handler class"), HandlerA->IsA<UNiagaraDataChannelHandler_GameplayBurst>());
	});

	It("RemoveDataChannel cleans up the world's handler and releases its data, and a later lookup builds a new handler", [this]()
	{
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable LazyInit(TEXT("fx.Niagara.DataChannels.AllowLazyHandlerInit"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: lazy data channel initialization is available"), LazyInit.IsValid()))
		{
			return;
		}
		UNiagaraDataChannel_GameplayBurst* Channel = MakeChannel<UNiagaraDataChannel_GameplayBurst>(Asset, [](UNiagaraDataChannel_GameplayBurst&) {});
		if (!TestNotNull(TEXT("Fixture: the GameplayBurst channel is built"), Channel))
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		FNiagaraWorldManager* WorldManager = TestWorld.GetWorldManager();
		UNiagaraDataChannelHandler* Handler = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(WorldManager, Channel);
		if (!TestNotNull(TEXT("Fixture: the world creates a handler"), Handler))
		{
			return;
		}
		TWeakPtr<FNiagaraDataChannelData> WeakData = FindBurstData(*Handler, *Channel, CellPointA, ENiagaraResourceAccess::WriteOnly);
		if (!TestTrue(TEXT("Fixture: the handler holds data for a written cell"), WeakData.IsValid()))
		{
			return;
		}

		WorldManager->RemoveDataChannel(Channel);
		TestFalse(TEXT("RemoveDataChannel releases the handler's per-cell data"), WeakData.IsValid());
		UNiagaraDataChannelHandler* NewHandler = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(WorldManager, Channel);
		TestNotNull(TEXT("A lookup after removal builds a handler again"), NewHandler);
		TestTrue(TEXT("The handler after removal is a new one"), NewHandler != Handler);
	});

	It("World teardown cleans up the world's handlers and releases their data", [this]()
	{
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable LazyInit(TEXT("fx.Niagara.DataChannels.AllowLazyHandlerInit"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: lazy data channel initialization is available"), LazyInit.IsValid()))
		{
			return;
		}
		UNiagaraDataChannel_GameplayBurst* Channel = MakeChannel<UNiagaraDataChannel_GameplayBurst>(Asset, [](UNiagaraDataChannel_GameplayBurst&) {});
		if (!TestNotNull(TEXT("Fixture: the GameplayBurst channel is built"), Channel))
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraDataChannelHandler* Handler = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(TestWorld.GetWorldManager(), Channel);
		if (!TestNotNull(TEXT("Fixture: the world creates a handler"), Handler))
		{
			return;
		}
		TWeakPtr<FNiagaraDataChannelData> WeakData = FindBurstData(*Handler, *Channel, CellPointA, ENiagaraResourceAccess::WriteOnly);
		if (!TestTrue(TEXT("Fixture: the handler holds data for a written cell"), WeakData.IsValid()))
		{
			return;
		}

		// Without garbage collection, so the world manager still exists and only its cleanup can release the data.
		TestWorld.Destroy(false);
		TestFalse(TEXT("World teardown releases the handler's per-cell data"), WeakData.IsValid());
	});

	/*
	 * GameplayBurst routing by owner and by gameplay tag. With the attached path set (bForceAttachToOwningComponent), data is
	 * keyed on the owning component instead of the world grid cell, so each owner gets its own data wherever it is. Without
	 * an owner, the gameplay tag is part of the cell key, so different tags in one cell get different data.
	 */
	It("GameplayBurst on the attached path routes by owner: two owners at one location get different data, one owner at two locations the same data", [this]()
	{
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable LazyInit(TEXT("fx.Niagara.DataChannels.AllowLazyHandlerInit"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: lazy data channel initialization is available"), LazyInit.IsValid()))
		{
			return;
		}
		UNiagaraDataChannel_GameplayBurst* Channel = MakeChannel<UNiagaraDataChannel_GameplayBurst>(Asset, [](UNiagaraDataChannel_GameplayBurst&) {});
		if (!TestNotNull(TEXT("Fixture: the GameplayBurst channel is built"), Channel) || !TestTrue(TEXT("Fixture: the channel layout is valid"), Channel->IsValid()))
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraDataChannelHandler* Handler = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(TestWorld.GetWorldManager(), Channel);
		if (!TestNotNull(TEXT("Fixture: the world creates a handler for the channel"), Handler))
		{
			return;
		}
		// Owners only need an identity and a location; no handler system is spawned, so they are never registered.
		TStrongObjectPtr<USceneComponent> OwnerA(NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transient));
		TStrongObjectPtr<USceneComponent> OwnerB(NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transient));
		OwnerA->SetWorldLocation(CellPointA);
		OwnerB->SetWorldLocation(CellPointA);

		bool bAllAttached = true;
		auto FindOwnedData = [&Handler, Channel, &bAllAttached](USceneComponent* Owner, const FVector& Location) -> FNiagaraDataChannelDataPtr
		{
			FNDCAccessContextInst Context(Channel->GetAccessContextType());
			FNDCAccessContext_GameplayBurst* Burst = Context.Get<FNDCAccessContext_GameplayBurst>();
			if (Burst == nullptr)
			{
				bAllAttached = false;
				return nullptr;
			}
			Burst->OwningComponent = Owner;
			Burst->bForceAttachToOwningComponent = true;
			Burst->Location = Location;
			Burst->bOverrideLocation = true;
			FNiagaraDataChannelDataPtr Data = Handler->FindData(Context, ENiagaraResourceAccess::WriteOnly);
			bAllAttached &= Burst->bAttachedToOwningComponent;
			return Data;
		};

		const FNiagaraDataChannelDataPtr DataA = FindOwnedData(OwnerA.Get(), CellPointA);
		const FNiagaraDataChannelDataPtr DataB = FindOwnedData(OwnerB.Get(), CellPointA);
		OwnerA->SetWorldLocation(FarPoint);
		const FNiagaraDataChannelDataPtr DataAMoved = FindOwnedData(OwnerA.Get(), FarPoint);
		const FNiagaraDataChannelDataPtr CellData = FindBurstData(*Handler, *Channel, CellPointA, ENiagaraResourceAccess::WriteOnly);
		if (!TestTrue(TEXT("Fixture: every access uses the GameplayBurst context and reports the attached path"), bAllAttached)
			|| !TestTrue(TEXT("Every access finds data"), DataA.IsValid() && DataB.IsValid() && DataAMoved.IsValid() && CellData.IsValid()))
		{
			return;
		}
		TestTrue(TEXT("Two owners at the same location get different data"), DataA != DataB);
		TestTrue(TEXT("One owner at two locations, several cells apart, gets the same data"), DataAMoved == DataA);
		TestTrue(TEXT("An owner's data is not the world cell's data at the same location"), DataA != CellData && DataB != CellData);
	});

	It("GameplayBurst keys cell data by gameplay tag: different tags in one cell get different data, the same tag the same data", [this]()
	{
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable LazyInit(TEXT("fx.Niagara.DataChannels.AllowLazyHandlerInit"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: lazy data channel initialization is available"), LazyInit.IsValid()))
		{
			return;
		}
		UNiagaraDataChannel_GameplayBurst* Channel = MakeChannel<UNiagaraDataChannel_GameplayBurst>(Asset, [](UNiagaraDataChannel_GameplayBurst&) {});
		if (!TestNotNull(TEXT("Fixture: the GameplayBurst channel is built"), Channel) || !TestTrue(TEXT("Fixture: the channel layout is valid"), Channel->IsValid()))
		{
			return;
		}
		FNameProperty* TagNameProperty = FindFProperty<FNameProperty>(FGameplayTag::StaticStruct(), TEXT("TagName"));
		if (!TestNotNull(TEXT("Fixture: FGameplayTag exposes its TagName property"), TagNameProperty))
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		UNiagaraDataChannelHandler* Handler = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(TestWorld.GetWorldManager(), Channel);
		if (!TestNotNull(TEXT("Fixture: the world creates a handler for the channel"), Handler))
		{
			return;
		}

		// The routing key reads only the tag's name. The tags are set by name through reflection rather than registered with
		// the gameplay tags manager, so the test does not add entries to the editor's global tag dictionary.
		auto FindTaggedData = [&Handler, Channel, TagNameProperty](FName TagName, const FVector& Location, ENiagaraResourceAccess Access) -> FNiagaraDataChannelDataPtr
		{
			FNDCAccessContextInst Context(Channel->GetAccessContextType());
			FNDCAccessContext_GameplayBurst* Burst = Context.Get<FNDCAccessContext_GameplayBurst>();
			if (Burst == nullptr)
			{
				return nullptr;
			}
			TagNameProperty->SetPropertyValue_InContainer(&Burst->GameplayTag, TagName);
			Burst->Location = Location;
			Burst->bOverrideLocation = true;
			return Handler->FindData(Context, Access);
		};

		const FName TagRed(TEXT("NiagaraTest.Routing.Red"));
		const FName TagBlue(TEXT("NiagaraTest.Routing.Blue"));
		const FNiagaraDataChannelDataPtr Red = FindTaggedData(TagRed, CellPointA, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr Blue = FindTaggedData(TagBlue, CellPointA, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr Untagged = FindTaggedData(NAME_None, CellPointA, ENiagaraResourceAccess::WriteOnly);
		const FNiagaraDataChannelDataPtr ReadRed = FindTaggedData(TagRed, CellPointB, ENiagaraResourceAccess::ReadOnly);
		if (!TestTrue(TEXT("Every access finds data"), Red.IsValid() && Blue.IsValid() && Untagged.IsValid() && ReadRed.IsValid()))
		{
			return;
		}
		TestTrue(TEXT("Different gameplay tags at the same location get different data"), Red != Blue);
		TestTrue(TEXT("A tagged access and an untagged access at the same location get different data"), Red != Untagged && Blue != Untagged);
		TestTrue(TEXT("A read with the same tag elsewhere in the cell sees the tag's data"), ReadRed == Red);
	});
}


/**
 * A GameplayBurst cell spawns its handler system on first access. When that system has completed, fresh data published
 * into the cell must restart it; with no new data it must stay complete. Without the restart, later bursts in a cell
 * whose handler effect has finished are silently never shown. The handler system simulates, hence NonNullRHI.
 */
BEGIN_DEFINE_SPEC(FNiagaraDataChannelReceiverRestartSpec, "Niagara.Runtime.DataChannels.ReceiverRestart",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
	TStrongObjectPtr<UNiagaraDataChannelAsset> Asset;
	TStrongObjectPtr<UNiagaraSystem> HandlerSystem;
END_DEFINE_SPEC(FNiagaraDataChannelReceiverRestartSpec)

void FNiagaraDataChannelReceiverRestartSpec::Define()
{
	using namespace NiagaraDataChannelRoutingTestsLocal;

	AfterEach([this]()
	{
		Asset.Reset();
		HandlerSystem.Reset();
	});

	It("restarts a completed handler system when fresh data arrives in its cell, and not before", [this]()
	{
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable LazyInit(TEXT("fx.Niagara.DataChannels.AllowLazyHandlerInit"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: lazy data channel initialization is available"), LazyInit.IsValid()))
		{
			return;
		}
		UE::Niagara::RuntimeTest::FNiagaraScopedConsoleVariable RestartReceivers(TEXT("fx.Niagara.DataChannels.NDCMapBase.RestartCompletedReceivers"), TEXT("1"));
		if (!TestTrue(TEXT("Fixture: receiver restart is available"), RestartReceivers.IsValid()))
		{
			return;
		}
		HandlerSystem.Reset(UE::Niagara::RuntimeTest::LoadCompiledTemplateSystem(TEXT("/Niagara/DefaultAssets/Templates/Systems/DirectionalBurst.DirectionalBurst")));
		UNiagaraDataChannel_GameplayBurst* Channel = MakeChannel<UNiagaraDataChannel_GameplayBurst>(Asset, [](UNiagaraDataChannel_GameplayBurst&) {});
		if (!TestTrue(TEXT("Fixture: the DirectionalBurst template loads and is ready to run"), HandlerSystem.IsValid())
			|| !TestNotNull(TEXT("Fixture: the GameplayBurst channel is built"), Channel))
		{
			return;
		}
		FNiagaraRuntimeTestWorld TestWorld(EWorldType::Game);
		FNiagaraWorldManager* WorldManager = TestWorld.GetWorldManager();
		UNiagaraDataChannelHandler* Handler = FNiagaraDataChannelDebugUtilities::FindDataChannelHandler(WorldManager, Channel);
		if (!TestNotNull(TEXT("Fixture: the world creates a handler"), Handler))
		{
			return;
		}

		FNDCAccessContextInst Context(Channel->GetAccessContextType());
		FNDCAccessContext_GameplayBurst* Burst = Context.Get<FNDCAccessContext_GameplayBurst>();
		if (!TestNotNull(TEXT("Fixture: the channel uses the GameplayBurst access context"), Burst))
		{
			return;
		}
		Burst->Location = CellPointA;
		Burst->bOverrideLocation = true;
		Burst->bOverrideSystemToSpawn = true;
		Burst->SystemToSpawn = HandlerSystem.Get();
		const FNiagaraDataChannelDataPtr Data = Handler->FindData(Context, ENiagaraResourceAccess::WriteOnly);
		TArray<UNiagaraComponent*> Spawned;
		Burst->GetSpawnedSystems(Spawned);
		if (!TestTrue(TEXT("Fixture: the first write to a cell finds its data"), Data.IsValid())
			|| !TestEqual(TEXT("The first write to a cell spawns one handler system"), Spawned.Num(), 1))
		{
			return;
		}
		UNiagaraComponent* Receiver = Spawned[0];
		if (!TestNotNull(TEXT("Fixture: the handler system component exists"), Receiver))
		{
			return;
		}

		auto RunChannelFrame = [WorldManager]()
		{
			constexpr float DeltaSeconds = 1.0f / 30.0f;
			FNiagaraDataChannelDebugUtilities::BeginFrame(WorldManager, DeltaSeconds);
			FNiagaraDataChannelDebugUtilities::Tick(WorldManager, DeltaSeconds, TG_PrePhysics);
			FNiagaraDataChannelDebugUtilities::Tick(WorldManager, DeltaSeconds, TG_DuringPhysics);
			FNiagaraDataChannelDebugUtilities::EndFrame(WorldManager, DeltaSeconds);
		};

		Receiver->DeactivateImmediate();
		if (!TestTrue(TEXT("Fixture: the handler system is complete after DeactivateImmediate"), Receiver->IsComplete()))
		{
			return;
		}
		RunChannelFrame();
		TestTrue(TEXT("Without new data a completed handler system stays complete"), Receiver->IsComplete());

		FNiagaraDataChannelPublishRequest Request;
		Request.GameData = Channel->CreateGameData();
		Request.GameData->SetNum(1);
		Request.bVisibleToGame = true;
		Request.bVisibleToCPUSims = true;
		Data->Publish(Request);
		RunChannelFrame();
		TestFalse(TEXT("Fresh data in the cell restarts its completed handler system"), Receiver->IsComplete());
		TestTrue(TEXT("The restarted handler system is active"), Receiver->IsActive());
	});
}

#endif
