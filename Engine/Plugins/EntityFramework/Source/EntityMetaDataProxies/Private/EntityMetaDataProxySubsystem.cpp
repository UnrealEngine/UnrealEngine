// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataProxySubsystem.h"

#include "Engine/World.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataProxiesLog.h"
#include "EntityWorldMetaData.h"
#include "HAL/IConsoleManager.h"
#include "MassEntitySubsystem.h"
#include "Subsystems/SubsystemCollection.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityMetaDataProxySubsystem)

namespace UE::EntityMetaData::ProxiesPrivate
{
	static bool bProxiesEnabled = true;
	static FAutoConsoleVariableRef CVarProxiesEnabled(
		TEXT("SceneGraph.EntityMetaData.Proxies"), bProxiesEnabled,
		TEXT("Presents the entities of editor worlds that are not loaded, from the entity metadata of their packages: their meshes are drawn")
		TEXT(" and collided with as the loaded entities' are. Needs SceneGraph.EntityMetaData.Enabled and")
		TEXT(" SceneGraph.EntityMetaData.DontLoadExternalEntities. Read when a world is loaded."));

	/** Whether worlds load without their external entities: when they load them all, there is nothing to present for them. */
	static bool AreExternalEntitiesLeftUnloaded()
	{
		// The variable of the EntityMetaData module, which has no accessor for it
		const IConsoleVariable* DontLoadExternalEntities = IConsoleManager::Get().FindConsoleVariable(TEXT("SceneGraph.EntityMetaData.DontLoadExternalEntities"));
		return DontLoadExternalEntities && DontLoadExternalEntities->GetBool();
	}

	static void DumpProxies(const TArray<FString>& Args, UWorld* World)
	{
		const UEntityMetaDataProxySubsystem* Subsystem = UEntityMetaDataProxySubsystem::Get(World);
		const FEntityMetaDataProxies* Proxies = Subsystem ? Subsystem->GetProxies() : nullptr;
		if (!Proxies)
		{
			UE_LOGF(LogEntityMetaDataProxies, Display, "No entity metadata proxies for world '%ls' (SceneGraph.EntityMetaData.Enabled, SceneGraph.EntityMetaData.DontLoadExternalEntities and SceneGraph.EntityMetaData.Proxies, editor worlds only)",
				*GetNameSafe(World));
			return;
		}

		UE_LOGF(LogEntityMetaDataProxies, Display, "Entity metadata proxies of '%ls': %d entities presented, %d of them with a body, %d waiting for their assets, %d loaded and presenting themselves",
			*GetNameSafe(World), Proxies->Num(FEntityMetaDataProxies::EProxyState::Built), Proxies->NumBodies(),
			Proxies->Num(FEntityMetaDataProxies::EProxyState::WaitingForAssets), Proxies->Num(FEntityMetaDataProxies::EProxyState::Loaded));
	}

	static FAutoConsoleCommandWithWorldAndArgs CmdDumpProxies(
		TEXT("SceneGraph.EntityMetaData.Proxies.Dump"),
		TEXT("Logs how many entities of the world the entity metadata proxies present, wait for, and leave to their loaded selves."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&DumpProxies)
	);
}

UEntityMetaDataProxySubsystem* UEntityMetaDataProxySubsystem::Get(const UWorld* InWorld)
{
	return InWorld ? InWorld->GetSubsystem<UEntityMetaDataProxySubsystem>() : nullptr;
}

bool UEntityMetaDataProxySubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return UE::EntityMetaData::ProxiesPrivate::bProxiesEnabled && UE::EntityMetaData::IsEnabled()
		&& UE::EntityMetaData::ProxiesPrivate::AreExternalEntitiesLeftUnloaded() && Super::ShouldCreateSubsystem(Outer);
}

bool UEntityMetaDataProxySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// Where UEntityWorldMetaData, which holds the world's resolved entity tree, is
	return WorldType == EWorldType::Editor;
}

void UEntityMetaDataProxySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// The proxies are Mass entities of the world
	Collection.InitializeDependency<UMassEntitySubsystem>();

	TreeRemovingHandle = UEntityWorldMetaData::OnResolvedTreeRemoving().AddUObject(this, &UEntityMetaDataProxySubsystem::OnTreeRemoving);

	// From the core ticker rather than from the world: outside the world tick Mass is not processing, so proxies are created right away
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEntityMetaDataProxySubsystem::Tick));
}

void UEntityMetaDataProxySubsystem::PreDeinitialize()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	TickHandle.Reset();
	UEntityWorldMetaData::OnResolvedTreeRemoving().Remove(TreeRemovingHandle);
	TreeRemovingHandle.Reset();
	Proxies.Reset();

	Super::PreDeinitialize();
}

void UEntityMetaDataProxySubsystem::OnTreeRemoving(UWorld* InWorld, UE::EntityMetaData::Read::FResolvedEntityTree& InTree)
{
	if (InWorld == GetWorld())
	{
		Proxies.Reset();
	}
}

bool UEntityMetaDataProxySubsystem::Tick(float DeltaTime)
{
	if (!Proxies)
	{
		// From the first tick the world has a tree: GetResolvedTree builds it, and the proxies then follow it. Also once a test turned the
		// metadata off and on again, which removes the tree and makes another
		UWorld* World = GetWorld();
		UEntityWorldMetaData* WorldMetaData = UEntityWorldMetaData::Get(World);
		UE::EntityMetaData::Read::FResolvedEntityTree* Tree = WorldMetaData && WorldMetaData->HasResolvedTree() ? WorldMetaData->GetResolvedTree() : nullptr;
		if (World && Tree)
		{
			Proxies = MakeUnique<UE::EntityMetaData::FEntityMetaDataProxies>(*World, *Tree);
		}
	}

	if (Proxies)
	{
		Proxies->Tick();
	}
	return true;
}
