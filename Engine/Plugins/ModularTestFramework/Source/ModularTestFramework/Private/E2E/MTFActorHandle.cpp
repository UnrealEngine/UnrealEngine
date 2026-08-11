// Copyright Epic Games, Inc. All Rights Reserved.

#include "E2E/MTFActorHandle.h"

#include "E2E/MTFHandleResolveCache.h"
#include "E2E/MTFNetIDDerive.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

bool FActorHandle::IsValid() const
{
	return bHasServerActor || ServerActor.IsValid() || NetID.IsValid() || !ServerActorPath.IsNull();
}

FActorHandle FActorHandle::FromActor(AActor* Actor, EMTFRoleMask InRoleMask)
{
	FActorHandle Out;
	Out.ServerActor = Actor;
	Out.RoleMask = InRoleMask;
	Out.bHasServerActor = Actor != nullptr;
	Out.NetID = UE::MTF::Private::EnsureNetIDFromUObject(Actor);
	if (Actor != nullptr)
	{
		Out.ServerActorPath = FSoftObjectPath(Actor);
	}
	return Out;
}

FActorHandle FActorHandle::FromNetID(const UE::Net::FNetIDVariant& InNetID, EMTFRoleMask InResidence)
{
	FActorHandle Handle;
	Handle.NetID = InNetID;
	Handle.RoleMask = InResidence;
	return Handle;
}

void FActorHandle::Refresh(UWorld* TargetWorld)
{
	// Null world means no resolver context; leave NetID intact rather than silently zeroing it.
	if (TargetWorld == nullptr)
	{
		return;
	}

	// A refused resolve (dead or mid-destroy actor) is not evidence the identity is wrong, so keep the last known NetID instead of clearing it.
	if (AActor* Resolved = ResolveBase(TargetWorld))
	{
		NetID = UE::MTF::Private::MakeNetIDFromUObject(Resolved);
	}
}

bool FActorHandle::Serialize(FArchive& Ar)
{
	// Late-bind: NetID may have been empty at FromActor() time if Iris hadn't registered yet.
	if (Ar.IsSaving() && !NetID.IsValid())
	{
		if (AActor* Server = ServerActor.Get())
		{
			NetID = UE::MTF::Private::MakeNetIDFromUObject(Server);
		}
	}

	if (Ar.IsLoading() || Ar.IsSaving())
	{
		UScriptStruct* Struct = FActorHandle::StaticStruct();
		Struct->SerializeTaggedProperties(Ar, reinterpret_cast<uint8*>(this), Struct, nullptr);
	}
	Ar << NetID;
	return !Ar.IsError();
}

AActor* FActorHandle::ResolveBase(UWorld* TargetWorld) const
{
	if (TargetWorld == nullptr)
	{
		return nullptr;
	}

	if (AActor* Server = ServerActor.Get())
	{
		if (Server->GetWorld() == TargetWorld && UE::MTF::Private::IsLiveForHandleResolve(Server))
		{
			UE::MTF::Private::FMTFHandleResolveCache::Get().Cache(ServerActorPath, Server);
			return Server;
		}
	}

	// Returns a live actor by original path even when the path itself no longer resolves (reparent); proven load-bearing by a join-in-progress reparent test.
	if (UObject* Cached = UE::MTF::Private::FMTFHandleResolveCache::Get().Lookup(ServerActorPath, TargetWorld))
	{
		if (AActor* CachedActor = Cast<AActor>(Cached); UE::MTF::Private::IsLiveForHandleResolve(CachedActor))
		{
			return CachedActor;
		}
	}

	if (NetID.IsValid())
	{
		if (AActor* Resolved = Cast<AActor>(UE::MTF::Private::ResolveUObjectFromNetIDInWorld(NetID, TargetWorld)))
		{
			UE::MTF::Private::FMTFHandleResolveCache::Get().Cache(ServerActorPath, Resolved);
			return Resolved;
		}
	}

	if (!ServerActorPath.IsNull())
	{
		if (UObject* Obj = ServerActorPath.ResolveObject())
		{
			if (AActor* Actor = Cast<AActor>(Obj); UE::MTF::Private::IsLiveForHandleResolve(Actor) && Actor->GetWorld() == TargetWorld)
			{
				UE::MTF::Private::FMTFHandleResolveCache::Get().Cache(ServerActorPath, Actor);
				return Actor;
			}
		}
	}

	return nullptr;
}
