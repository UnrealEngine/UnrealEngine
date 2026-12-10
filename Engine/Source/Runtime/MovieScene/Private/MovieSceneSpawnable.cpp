// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MovieSceneSpawnable.h"
#include "UObject/UObjectAnnotation.h"
#include "MovieSceneSequence.h"
#include "MovieScene.h"
#include "MovieSceneFwd.h"
#include "IMovieScenePlayer.h"
#include "Misc/StringBuilder.h"
#include "GameFramework/Actor.h"
#include "Components/StaticMeshComponent.h"
#include "EntitySystem/MovieSceneSharedPlaybackState.h"
#include "HAL/IConsoleManager.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneSpawnable)

struct FIsSpawnable
{
	FIsSpawnable() : bIsSpawnable(false) {}
	explicit FIsSpawnable(bool bInIsSpawnable) : bIsSpawnable(bInIsSpawnable) {}

	bool IsDefault() const { return !bIsSpawnable; }

	bool bIsSpawnable;
};

static FUObjectAnnotationSparse<FIsSpawnable,true> SpawnablesAnnotation;

namespace UE::MovieScene
{
	static bool GUseReplicatedRefHandleForUnstableNetAddressableNames = true;
	static FAutoConsoleVariableRef CVarUseReplicatedRefHandleForUnstableNetAddressableNames(
		TEXT("Sequencer.UseReplicatedRefHandleForUnstableNetAddressableNames"),
		GUseReplicatedRefHandleForUnstableNetAddressableNames,
		TEXT("When enabled, a net-addressable spawnable whose addressing context actor is not name-stable ")
		TEXT("falls back to that actor's replicated NetRefHandle instead of its local FName. Iris-only.")
	);

	bool UseReplicatedRefHandleForUnstableNetAddressableNames()
	{
		return GUseReplicatedRefHandleForUnstableNetAddressableNames;
	}

	// Stopgap: OuterActor's FName isn't guaranteed to match between server and
	// client when it isn't name-stable; its NetRefHandle is, once replicated.
	static UE::Net::FNetRefHandle TryGetReplicatedRefHandle(AActor* OuterActor)
	{
		UReplicationSystem* RepSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(OuterActor);
		UObjectReplicationBridge* Bridge = RepSystem ? RepSystem->GetReplicationBridgeAs<UObjectReplicationBridge>() : nullptr;
		return Bridge ? Bridge->GetReplicatedRefHandle(OuterActor) : UE::Net::FNetRefHandle::GetInvalid();
	}
}

bool FMovieSceneSpawnable::IsSpawnableTemplate(const UObject& InObject)
{
	return !SpawnablesAnnotation.GetAnnotation(&InObject).IsDefault();
}

void FMovieSceneSpawnable::MarkSpawnableTemplate(const UObject& InObject)
{
	SpawnablesAnnotation.AddAnnotation(&InObject, FIsSpawnable(true));
}

void FMovieSceneSpawnable::CopyObjectTemplate(UObject& InSourceObject, UMovieSceneSequence& MovieSceneSequence)
{
	const FName ObjectName = ObjectTemplate ? ObjectTemplate->GetFName() : InSourceObject.GetFName();

	if (ObjectTemplate)
	{
		ObjectTemplate->Rename(*MakeUniqueObjectName(MovieSceneSequence.GetMovieScene(), ObjectTemplate->GetClass(), "ExpiredSpawnable").ToString());
		ObjectTemplate->MarkAsGarbage();
		ObjectTemplate = nullptr;
	}

	ObjectTemplate = MovieSceneSequence.MakeSpawnableTemplateFromInstance(InSourceObject, ObjectName);

	check(ObjectTemplate);

	MarkSpawnableTemplate(*ObjectTemplate);
	MovieSceneSequence.MarkPackageDirty();
}

FName FMovieSceneSpawnable::GetNetAddressableName(IMovieScenePlayer& Player, FMovieSceneSequenceID SequenceID) const
{
	return GetNetAddressableName(Player.GetSharedPlaybackState(), SequenceID);
}

FName FMovieSceneSpawnable::GetNetAddressableName(TSharedRef<const UE::MovieScene::FSharedPlaybackState> SharedPlaybackState, FMovieSceneSequenceID SequenceID) const
{
	UObject* AddressingContext = nullptr;

	if (IMovieScenePlayer* Player = UE::MovieScene::FPlayerIndexPlaybackCapability::GetPlayer(SharedPlaybackState))
	{
		AddressingContext = Player->AsUObject();
	}
	if (!AddressingContext)
	{
		if (UObject* PlaybackContext = SharedPlaybackState->GetPlaybackContext())
		{
			AddressingContext = PlaybackContext;
		}
	}

	if (!AddressingContext)
	{
		return NAME_None;
	}

	TStringBuilder<128> AddressableName;

	// Spawnable name
	AddressableName.Append(*Name, Name.Len());

	// SequenceID
	AddressableName.Appendf(TEXT("_0x%08X"), SequenceID.GetInternalValue());

	// Spawnable GUID
	AddressableName.Appendf(TEXT("_%08X%08X%08X%08X"), Guid.A, Guid.B, Guid.C, Guid.D);

	// Actor / player Name
	if (AActor* OuterActor = AddressingContext->GetTypedOuter<AActor>())
	{
		// Neither a stable name nor replication to fall back on: there is no way to make this
		// spawnable's net-addressable name consistent between server and client. FORT-1141787.
		ensureMsgf(OuterActor->IsNameStableForNetworking() || OuterActor->GetIsReplicated(),
			TEXT("Spawnable '%s' requested a net-addressable name, but its addressing context '%s' is neither name-stable nor replicated."), *Name, *OuterActor->GetName());

		if (UE::MovieScene::UseReplicatedRefHandleForUnstableNetAddressableNames()
			&& !OuterActor->IsNameStableForNetworking() && OuterActor->GetIsReplicated())
		{
			const UE::Net::FNetRefHandle StableHandle = UE::MovieScene::TryGetReplicatedRefHandle(OuterActor);
			if (StableHandle.IsValid())
			{
				AddressableName.Appendf(TEXT("_NRH%llu"), StableHandle.GetId());
				return FName(AddressableName.Len(), AddressableName.GetData());
			}

			// TODO (Sequencer/Networking): no valid NetRefHandle yet (not replicated to
			// this connection, or never will be) -- falls through to the unstable name below.
			UE_LOGF(LogMovieScene, Warning, "Spawnable '%ls' requested a net-addressable name under non-stable actor '%ls'; no replicated NetRefHandle available, falling back to local name.", *Name, *OuterActor->GetName());
		}

		AddressableName.AppendChar(TEXT('_'));
		OuterActor->GetFName().AppendString(AddressableName);
	}
	else
	{
		AddressableName.AppendChar(TEXT('_'));
		AddressingContext->GetFName().AppendString(AddressableName);
	}

	return FName(AddressableName.Len(), AddressableName.GetData());
}

void FMovieSceneSpawnable::AutoSetNetAddressableName()
{
	bNetAddressableName = false;

	AActor* Actor = Cast<AActor>(ObjectTemplate);
	if (Actor && Actor->FindComponentByClass<UStaticMeshComponent>() != nullptr)
	{
		bNetAddressableName = true;
	}
}
