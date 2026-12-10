// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TransformVerificationComponent.h"
#include "TransformEntityComponent.h"

#include "Engine/World.h"

#include "GameFramework/Actor.h"
#include "Net/UnrealNetwork.h"

#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"

#include "EntityReplicationUtil.h"

namespace TransformVerificationComponent::Private
{
	UObjectReplicationBridge* FindReplicationBridge(const UWorld* World)
	{
		if (!World)
		{
			return nullptr;
		}

		if (UReplicationSystem* RepSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(World))
		{
			return RepSystem->GetReplicationBridgeAs<UObjectReplicationBridge>();
		}

		return nullptr;
	}

	UE::Net::FNetRefHandle FindNetRefHandle(UObject* Obj, const UWorld* World)
	{
		if (!Obj || !World)
		{
			return UE::Net::FNetRefHandle{};
		}

		if (UObjectReplicationBridge* Bridge = FindReplicationBridge(World))
		{
			return Bridge->GetReplicatedRefHandle(Obj);
		}

		return UE::Net::FNetRefHandle{};
	}

	UObject* FindObjectFromHandle(UE::Net::FNetRefHandle NetHandle, const UWorld* World)
	{
		if (!NetHandle.IsValid() || !World)
		{
			return nullptr;
		}
		if (UObjectReplicationBridge* Bridge = FindReplicationBridge(World))
		{
			return Bridge->GetReplicatedObject(NetHandle);
		}
		return nullptr;
	}

	template<typename ObjectType>
	ObjectType* FindObjectFromHandle(UE::Net::FNetRefHandle NetHandle, const UWorld* World)
	{
		return Cast<ObjectType>(FindObjectFromHandle(NetHandle, World));
	}
}

void UTransformVerificationComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION_NOTIFY(UTransformVerificationComponent, ClientEntityData, COND_None, REPNOTIFY_OnChanged);
}

verse::entity* UTransformVerificationComponent::GetEntityFromNetIDVariant(const UWorld* World, const UE::Net::FNetIDVariant& NetIDVariant)
{
	if (NetIDVariant.GetVariant().IsType<UE::Net::FNetRefHandle>())
	{
		const UE::Net::FNetRefHandle EntityNetRefHandle = NetIDVariant.GetVariant().Get<UE::Net::FNetRefHandle>();
		return TransformVerificationComponent::Private::FindObjectFromHandle<verse::entity>(EntityNetRefHandle, World);
	}
	return nullptr;
}

UTransformVerificationComponent::UTransformVerificationComponent()
{
	SetIsReplicatedByDefault(true);
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
}

void UTransformVerificationComponent::BeginPlay()
{
	Super::BeginPlay();

	if (IsNetMode(NM_DedicatedServer))
	{
		SetComponentTickEnabled(false);
	}
}

void UTransformVerificationComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (!ServerEntityData.IsEmpty())
	{
		for (FServerEntityData& EntityData : ServerEntityData)
		{
			if (UWorld* World = GetWorld())
			{
				World->GetTimerManager().ClearTimer(EntityData.TimeoutHandle);
			}

			EntityData.VerseCallPtr->Return(verse::FExecutionContext::GetActiveContext(), false);
		}
		ServerEntityData.Empty();
	}

	ClientEntityData.Empty();
	ClientOnlyEntityDataMap.Empty();
	DeferredRemoveIDSet.Empty();

	Super::EndPlay(EndPlayReason);
}

void UTransformVerificationComponent::VerifyTransform(
	TVerseCall<bool> Call,
	verse::entity* InEntity,
	const FTransform& InExpectedTransform,
	bool bIsLocalTransform,
	float InTimeout, float InServerTimeout)
{
	if (UWorld* World = GetWorld())
	{
		using namespace UE::Net;
		FNetIDVariant EntityID = FNetIDVariant(TransformVerificationComponent::Private::FindNetRefHandle(InEntity, World));

		FServerEntityData& EntityData = ServerEntityData.Emplace_GetRef(FServerEntityData{
				.VerificationID = VerificationIDCounter,
				.EntityID = EntityID,
				.VerseCallPtr = MakeShared< TStrongVerseCall<bool> >(Call),
			});

		ensureMsgf(InServerTimeout >= InTimeout, TEXT("Server Timeout(%.2f) should be greater than or equal to Client Timeout(%.2f)."), InServerTimeout, InTimeout);
		World->GetTimerManager().SetTimer(EntityData.TimeoutHandle,
			[this, VerificationID = VerificationIDCounter]()
			{
				RemoveEntityFromVerification(VerificationID, ETransformVerifyResult::TimedOut);
			},
			InServerTimeout, false);

		ClientEntityData.Emplace(FClientEntityData{
				.VerificationID = VerificationIDCounter,
				.EntityID = FNetIDVariantWrapper(EntityID),
				.ExpectedTransform = InExpectedTransform,
				.bIsLocalTransform = bIsLocalTransform,
				.Timeout = InTimeout
			});

		VerificationIDCounter++;
		if (UE::Net::EntityReplicationUtil::IsServerWorld(World))
		{
			ValidateClientData();
		}
	}
}

void UTransformVerificationComponent::RemoveEntityFromVerification(uint64 VerificationID, ETransformVerifyResult VerifyResult)
{
	if (UWorld* World = GetWorld())
	{
		int32 ClientDataIndex = ClientEntityData.IndexOfByPredicate([VerificationID](const FClientEntityData& EntityData) {return EntityData.VerificationID == VerificationID; });

		int32 ServerDataIndex = ServerEntityData.IndexOfByPredicate([VerificationID](const FServerEntityData& EntityData) {return EntityData.VerificationID == VerificationID; });

		if (ServerEntityData.IsValidIndex(ServerDataIndex))
		{
			FServerEntityData& EntityData = ServerEntityData[ServerDataIndex];
			if (EntityData.TimeoutHandle.IsValid())
			{
				World->GetTimerManager().ClearTimer(EntityData.TimeoutHandle);
			}

			// Return true only if the verification result was reported as Succeeded.
			EntityData.VerseCallPtr->Return(verse::FExecutionContext::GetActiveContext(), VerifyResult == ETransformVerifyResult::Success);
			ServerEntityData.RemoveAt(ServerDataIndex);
		}

		if (ClientEntityData.IsValidIndex(ClientDataIndex))
		{
			ClientEntityData.RemoveAt(ClientDataIndex);
		}
	}
}

void UTransformVerificationComponent::ServerReportTransformVerification_Implementation(uint64 VerificationID, ETransformVerifyResult VerifyResult)
{
	RemoveEntityFromVerification(VerificationID, VerifyResult);
}

void UTransformVerificationComponent::ValidateClientData()
{
	if (UWorld* World = GetWorld())
	{
		TSet<uint64> RemoveEntitiesID;
		TArray<uint64> ClientOnlyDataMapKeys;
		ClientOnlyEntityDataMap.GetKeys(ClientOnlyDataMapKeys);
		for (const uint64& VerificationID : ClientOnlyDataMapKeys)
		{
			RemoveEntitiesID.Add(VerificationID);
		}

		for (const FClientEntityData& EntityData : ClientEntityData)
		{
			if (!ClientOnlyEntityDataMap.Contains(EntityData.VerificationID))
			{
				ClientOnlyEntityDataMap.Emplace(EntityData.VerificationID, FClientOnlyEntityData{
					.bEntityEverResolved = false,
					.EntityID = EntityData.EntityID,
					.ExpectedTransform = EntityData.ExpectedTransform,
					.bIsLocalTransform = EntityData.bIsLocalTransform,
					.Timeout = EntityData.Timeout,
					.Result = ETransformVerifyResult::Unverified,
				});
			}
			else
			{
				RemoveEntitiesID.Remove(EntityData.VerificationID);
			}
		}

		if (!RemoveEntitiesID.IsEmpty())
		{
			DeferredRemoveIDSet.Append(RemoveEntitiesID);
		}
	}
}

void UTransformVerificationComponent::OnRep_ClientEntityData()
{
	ValidateClientData();
}

void UTransformVerificationComponent::TickComponent(
	float DeltaTime,
	ELevelTick TickType,
	FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	if (UWorld* World = GetWorld())
	{
		for (TPair<uint64, FClientOnlyEntityData>& EntityDataPair : ClientOnlyEntityDataMap)
		{
			FClientOnlyEntityData& EntityData = EntityDataPair.Value;
			if (verse::entity* Entity = GetEntityFromNetIDVariant(World, EntityData.EntityID.NetID))
			{
				EntityData.bEntityEverResolved = true;
				const FTransform CurrentGlobalTransform = [Entity, bIsLocalTransform = EntityData.bIsLocalTransform]() {
					return bIsLocalTransform
						? UE::SceneGraphAPI::GetLocalFTransform(Entity)
						: UE::SceneGraphAPI::GetGlobalFTransform(Entity);
					}();

				if (CurrentGlobalTransform.Equals(EntityData.ExpectedTransform, KINDA_SMALL_NUMBER))
				{
					EntityData.Result = ETransformVerifyResult::Success;
					continue;
				}
			}

			EntityData.Timeout -= DeltaTime;
			if (EntityData.Timeout <= 0.0f)
			{
				EntityData.Result = EntityData.bEntityEverResolved
					? ETransformVerifyResult::TimedOut
					: ETransformVerifyResult::EntityNotResolved;
			}
		}

		for (TPair<uint64, FClientOnlyEntityData>& EntityDataPair : ClientOnlyEntityDataMap)
		{
			FClientOnlyEntityData& EntityData = EntityDataPair.Value;
			if (EntityData.Result != ETransformVerifyResult::Unverified)
			{
				DeferredRemoveIDSet.Add(EntityDataPair.Key);
			}
		}

		if (!DeferredRemoveIDSet.IsEmpty())
		{
			for (uint64 RemoveID : DeferredRemoveIDSet)
			{
				if (FClientOnlyEntityData* ClientOnlyData = ClientOnlyEntityDataMap.Find(RemoveID))
				{
					ServerReportTransformVerification(RemoveID, ClientOnlyData->Result);
				}
				ClientOnlyEntityDataMap.Remove(RemoveID);
			}

			DeferredRemoveIDSet.Empty();
		}
	}
}
