// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Origin.h"

#include "Components/MeshComponent.h"
#include "Components/SkinnedMeshComponent.h"
#include "ExecutionManager.h"
#include "GameFramework/Actor.h"
#include "Net/UnrealNetwork.h"
#include "SpatialMath/Transform.h"
#include "UObject/CoreNet.h"
#include "UObject/CoreNetTypes.h"
#include "VerseString.h"

#include "SceneGraph.origin_proxy_provider.gen.ipp"
#include "SceneGraph.origin_proxy.gen.ipp"
#include "SceneGraph.entity_origin_proxy.gen.ipp"
#include "SceneGraph.entity_origin.gen.ipp"
#include "SceneGraph.actor_data.gen.ipp"
#include "SceneGraph.actor_origin.gen.ipp"
#include "SceneGraph.socket_origin.gen.ipp"

namespace verse
{

// ----------------------------------------------------------------
// origin_proxy
// ----------------------------------------------------------------
ORIGIN_PROXY_IMPL()

void origin_proxy::BeginDestroy()
{
	UnregisterOriginChangedConnector();

	UObject::BeginDestroy();
}

const FUpdateConnector& origin_proxy::GetOriginChangedConnector() const
{
	RegisterOriginChangedConnector();
	return OriginChangedConnector;
}

void origin_proxy::RegisterOriginChangedConnector() const
{
	if (!OriginChangedConnector.IsConnected())
	{
		OriginChangedConnector = FExecutionManager::Get().RegisterSyncNode(TEXT("OriginProxyChanged"), /*bSignalable*/true, FUpdateDependencies());
	}
}

void origin_proxy::UnregisterOriginChangedConnector() const
{
	if (OriginChangedConnector.IsConnected())
    {
    	if (FExecutionManager* ExecutionManager = FExecutionManager::TryGet())
    	{
    		ExecutionManager->Unregister(OriginChangedConnector);
    	}
    }
}

void origin_proxy::OnOriginChanged() const
{
	if (OriginChangedConnector.IsConnected())
    {
    	FExecutionManager::Get().Signal(OriginChangedConnector);
    }
}

void origin_proxy::OnRep_FallbackTransform()
{
	OnOriginChanged();
}

bool origin_proxy::IsSupportedForNetworking() const
{
	return true;
}

void origin_proxy::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	for (TFieldIterator<FProperty> It(GetClass(), EFieldIterationFlags::IncludeSuper); It; ++It)
	{
		FProperty* Prop = *It;
		if (Prop && Prop->HasAnyPropertyFlags(CPF_Net))
		{
			OutLifetimeProps.AddUnique(FLifetimeProperty(Prop->RepIndex, Prop->GetBlueprintReplicationCondition(), REPNOTIFY_OnChanged, false));
		}
	}
}

// ----------------------------------------------------------------
// entity_origin_proxy
// ----------------------------------------------------------------
ENTITY_ORIGIN_PROXY_IMPL()

void entity_origin_proxy::OnRep_Entity()
{
	OnOriginChanged();
}

// ----------------------------------------------------------------
// entity_origin
// ----------------------------------------------------------------
ENTITY_ORIGIN_IMPL()

void entity_origin::OnRep_Entity()
{
	OnOriginChanged();
}

// ----------------------------------------------------------------
// actor_origin
// ----------------------------------------------------------------
ACTOR_ORIGIN_IMPL()

const FUpdateConnector& actor_origin::GetTransformChangedConnector() const
{
	RegisterTransformChangedConnector();
	return TransformChangedConnector;
}

void actor_origin::RegisterTransformChangedConnector() const
{
	if (!TransformChangedConnector.IsConnected())
	{
		TransformChangedConnector = FExecutionManager::Get().RegisterSyncNode(TEXT("OriginTransformChanged"), /*bSignalable*/true, FUpdateDependencies());
		RegisterTransformChangedDelegate(GetActorNative());
	}
}

void actor_origin::UnregisterTransformChangedConnector() const
{
	if (TransformChangedConnector.IsConnected())
    {
    	if (FExecutionManager* ExecutionManager = FExecutionManager::TryGet())
    	{
    		ExecutionManager->Unregister(TransformChangedConnector);
    	}
    }
}

void actor_origin::RegisterTransformChangedDelegate(const AActor* OriginActor) const
{
	if (TransformChangedConnector.IsConnected() && !TransformChangedDelegateHandle.IsValid() && OriginActor && OriginActor->GetRootComponent())
    {
    	TransformChangedDelegateHandle = OriginActor->GetRootComponent()->TransformUpdated.AddUObject(const_cast<actor_origin*>(this), &actor_origin::HandleTransformUpdated);
    }
}

void actor_origin::UnregisterTransformChangedDelegate(const AActor* OriginActor) const
{
	if (TransformChangedDelegateHandle.IsValid() && OriginActor && OriginActor->GetRootComponent())
	{
		OriginActor->GetRootComponent()->TransformUpdated.Remove(TransformChangedDelegateHandle);
	}
	TransformChangedDelegateHandle.Reset();
}

void actor_origin::HandleTransformUpdated(USceneComponent* UpdatedComponent, EUpdateTransformFlags UpdateTransformFlags, ETeleportType Teleport)
{
	OnTransformChanged();
}

void actor_origin::OnTransformChanged() const
{
	if (TransformChangedConnector.IsConnected())
    {
    	FExecutionManager::Get().Signal(TransformChangedConnector);
    }
}

void actor_origin::OnRep_ActorData()
{
	const AActor* PreviousActor = PreviousReplicatedActor.Get();
	UnregisterTransformChangedDelegate(PreviousActor);
	PreviousReplicatedActor = GetActorNative();
	
	RegisterTransformChangedDelegate(GetActorNative());
    OnTransformChanged();
}

bool actor_origin::IsSupportedForNetworking() const
{
	return true;
}

void actor_origin::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	for (TFieldIterator<FProperty> It(GetClass(), EFieldIterationFlags::IncludeSuper); It; ++It)
	{
		FProperty* Prop = *It;
		if (Prop && Prop->HasAnyPropertyFlags(CPF_Net))
		{
			OutLifetimeProps.AddUnique(FLifetimeProperty(Prop->RepIndex, Prop->GetBlueprintReplicationCondition(), REPNOTIFY_OnChanged, false));
		}
	}
}
	
void actor_origin::BeginDestroy()
{
	UnregisterTransformChangedDelegate(GetActorNative());
	
	UnregisterTransformChangedConnector();
	
	UObject::BeginDestroy();
}

void actor_origin::SetActorNative(TNonNullPtr<AActor> InActor)
{
	UnregisterTransformChangedDelegate(GetActorNative());
	
	FActorOriginData NewData;
	NewData.WeakActor = InActor;
	ActorData.Init(NewData, this);

	RegisterTransformChangedDelegate(GetActorNative());
	
	OnTransformChanged();
}

const AActor* actor_origin::GetActorNative() const
{
	return ActorData->WeakActor.Get();
}

void actor_origin::GetTransform(FVTransform& OutTransform) const
{
	OutTransform = VerseSpatialMath::CreateFromFTransform(GetTransformNative());
}

FTransform actor_origin::GetTransformNative() const
{
	if (const AActor* ActorPtr = GetActorNative())
	{
		return ActorPtr->GetActorTransform();
	}
	return FTransform::Identity;
}

// ----------------------------------------------------------------
// socket_origin
// ----------------------------------------------------------------
SOCKET_ORIGIN_IMPL()

FTransform socket_origin::GetTransformNative() const
{
	if (const AActor* ActorPtr = GetActorNative())
	{
		FName SocketNameAsFName = *VerseStringToFString(SocketName.Get());
		if (UMeshComponent* MeshComponent = ActorPtr->FindComponentByClass<UMeshComponent>())
		{
			return MeshComponent->GetSocketTransform(SocketNameAsFName);
		}
		else if (USceneComponent* RootComponent = ActorPtr->GetRootComponent())
		{
			return RootComponent->GetSocketTransform(SocketNameAsFName);
		}
	}
	return Super::GetTransformNative();
}

void socket_origin::SetSocketNameNative(FString const& InSocketName)
{
	SocketName.Set(FStringToVerseString(InSocketName), this);
}

FString socket_origin::GetSocketNameNative() const
{
	return VerseStringToFString(SocketName.Get());
}

void socket_origin::RegisterTransformChangedDelegate(const AActor* OriginActor) const
{
	// Bones are only updated on the client
	if (OriginActor && !OriginActor->HasAuthority())
	{
		if (OriginActor && TransformChangedConnector.IsConnected() && !TransformChangedDelegateHandle.IsValid())
		{
			if (USkinnedMeshComponent* MeshComponent = OriginActor->FindComponentByClass<USkinnedMeshComponent>())
			{
				TransformChangedDelegateHandle = MeshComponent->RegisterOnBoneTransformsFinalizedDelegate(FOnBoneTransformsFinalizedMultiCast::FDelegate::CreateUObject(const_cast<socket_origin*>(this), &socket_origin::OnTransformChanged));
			}
		}
	}
	else
	{
		Super::RegisterTransformChangedDelegate(OriginActor);
	}
}

void socket_origin::UnregisterTransformChangedDelegate(const AActor* OriginActor) const
{
	// Bones are only updated on the client
	if (OriginActor && !OriginActor->HasAuthority())
	{
		if (OriginActor && TransformChangedDelegateHandle.IsValid())
		{
			if (USkinnedMeshComponent* MeshComponent = OriginActor->FindComponentByClass<USkinnedMeshComponent>())
			{
				MeshComponent->UnregisterOnBoneTransformsFinalizedDelegate(TransformChangedDelegateHandle);
			}
		}
		TransformChangedDelegateHandle.Reset();
	}
	else
	{
		Super::UnregisterTransformChangedDelegate(OriginActor);
	}
}

} // verse

// ---------------------------------------------------------------------------
// FOriginConnectorRegistry
// ---------------------------------------------------------------------------

TArray<FOriginConnectorRegistry::FEntry>& FOriginConnectorRegistry::GetEntries()
{
	static TArray<FEntry> Entries;
	return Entries;
}

void FOriginConnectorRegistry::Register(UClass* OriginClass, FGetConnectorFn GetFn, uint32 DependentTagSeed)
{
	check(OriginClass);
	check(GetFn);
	FEntry& Entry = GetEntries().AddDefaulted_GetRef();
	Entry.Class = OriginClass;
	Entry.GetFn = GetFn;
	Entry.DependentTagSeed = DependentTagSeed;
}

void FOriginConnectorRegistry::Unregister(UClass* OriginClass)
{
	GetEntries().RemoveAll([&](const FEntry& E) { return E.Class == OriginClass; });
}


const FUpdateConnector* FOriginConnectorRegistry::TryGetConnector(UObject* OriginObject)
{
	if (OriginObject)
	{		
		for (const FEntry& Entry : GetEntries())
		{
			if (OriginObject->IsA(Entry.Class))
			{
				return Entry.GetFn(OriginObject);
			}
		}
	}
	return nullptr;
}

uint32 FOriginConnectorRegistry::GetDependentTagSeed(UObject* OriginObject)
{
	if (OriginObject)
	{
		for (const FEntry& Entry : GetEntries())
		{
			if (OriginObject->IsA(Entry.Class))
			{
				return Entry.DependentTagSeed;
			}
		}
	}
	return 0;
}
