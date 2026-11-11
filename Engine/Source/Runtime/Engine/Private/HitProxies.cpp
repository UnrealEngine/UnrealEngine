// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	HitProxies.cpp: Hit proxy implementation.
=============================================================================*/

#include "HitProxies.h"
#include "CoreGlobals.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "GenericPlatform/ICursor.h"

/// @cond DOXYGEN_WARNINGS

#include UE_INLINE_GENERATED_CPP_BY_NAME(HitProxies)

IMPLEMENT_HIT_PROXY_BASE( HHitProxy, NULL );
IMPLEMENT_HIT_PROXY(HObject,HHitProxy);

/// @endcond

const FHitProxyId FHitProxyId::InvisibleHitProxyId( FHitProxyId::InvisibleIndex );


/** The global list of allocated hit proxies, indexed by hit proxy ID. */

class FHitProxyArray
{
	TSparseArray<HHitProxy*> HitProxies;
	/** Parallel to HitProxies, so that GetAllHitProxies keeps its element type. */
	TArray<uint64> CreationSerials;
	uint64 LastCreationSerial = 0;
	FTransactionallySafeCriticalSection Lock;
public:

	static FHitProxyArray& Get()
	{
		static FHitProxyArray Singleton;
		return Singleton;
	}

	void Remove(int32 Index)
	{
		UE::TScopeLock ScopeLock(Lock);
		HitProxies.RemoveAt(Index);
	}

	int32 Add(HHitProxy* Proxy)
	{
		UE::TScopeLock ScopeLock(Lock);
		const int32 Index = HitProxies.Add(Proxy);
		if (Index >= CreationSerials.Num())
		{
			CreationSerials.SetNumUninitialized(HitProxies.GetMaxIndex());
		}
		CreationSerials[Index] = ++LastCreationSerial;
		return Index;
	}

	HHitProxy* GetHitProxyById(int32 Index, uint64 MaxCreationSerial)
	{
		UE::TScopeLock ScopeLock(Lock);
		if (Index >= 0 && Index < HitProxies.GetMaxIndex() && HitProxies.IsAllocated(Index) && CreationSerials[Index] <= MaxCreationSerial)
		{
			return HitProxies[Index];
		}
		else
		{
			return nullptr;
		}
	}

	uint64 GetLastCreationSerial()
	{
		UE::TScopeLock ScopeLock(Lock);
		return LastCreationSerial;
	}

	const TSparseArray<HHitProxy*>& GetAllHitProxies() const
	{
		return HitProxies;
	}
};

static struct FForceInitHitProxyBeforeMain
{
	FForceInitHitProxyBeforeMain()
	{
		// we don't want this to be initialized by two threads at once, so we will set it up before main starts
		FHitProxyArray::Get();
	}
} ForceInitHitProxyBeforeMain;

FHitProxyId::FHitProxyId(FColor Color)
{
	Index = ((int32)Color.R << 16) | ((int32)Color.G << 8) | ((int32)Color.B << 0) | ((int32)Color.A << 24);
}

FColor FHitProxyId::GetColor() const
{
	return FColor(
		((Index >> 16) & 0xff),
		((Index >> 8) & 0xff),
		((Index >> 0) & 0xff),
		((Index >> 24) & 0xff)
		);
}

HHitProxy::HHitProxy(EHitProxyPriority InPriority, bool bInAlwaysAllowsTranslucentPrimitives):
	Priority(InPriority),
	OrthoPriority(InPriority)
{
	InitHitProxy(bInAlwaysAllowsTranslucentPrimitives);
}

HHitProxy::HHitProxy(EHitProxyPriority InPriority, EHitProxyPriority InOrthoPriority, bool bInAlwaysAllowsTranslucentPrimitives):
	Priority(InPriority),
	OrthoPriority(InOrthoPriority)
{
	InitHitProxy(bInAlwaysAllowsTranslucentPrimitives);
}

HHitProxy::~HHitProxy()
{
	check(IsInGameThread());
	FHitProxyArray::Get().Remove(Id.Index);
}

void HHitProxy::InitHitProxy(bool bInAlwaysAllowsTranslucentPrimitives)
{
	// Allocate an entry in the global hit proxy array for this hit proxy, and use the index as the hit proxy's ID.
	Id = FHitProxyId(FHitProxyArray::Get().Add(this), bInAlwaysAllowsTranslucentPrimitives);
}

bool HHitProxy::IsA(HHitProxyType* TestType) const
{
	bool bIsInstance = false;
	for(HHitProxyType* Type = GetType();Type;Type = Type->GetParent())
	{
		if(Type == TestType)
		{
			bIsInstance = true;
			break;
		}
	}
	return bIsInstance;
}

EMouseCursor::Type HHitProxy::GetMouseCursor()
{
	return EMouseCursor::Default;
}

FTypedElementHandle HHitProxy::GetElementHandle() const
{
	return FTypedElementHandle();
}

HHitProxy* GetHitProxyById(FHitProxyId Id)
{
	return GetHitProxyById(Id, MAX_uint64);
}

HHitProxy* GetHitProxyById(FHitProxyId Id, uint64 MaxCreationSerial)
{
	int32 IndexIgnoringAlpha = Id.Index & FHitProxyId::RenderedIndexMask;
	return FHitProxyArray::Get().GetHitProxyById(IndexIgnoringAlpha, MaxCreationSerial);
}

uint64 GetHitProxyCreationSerial()
{
	return FHitProxyArray::Get().GetLastCreationSerial();
}

ENGINE_API const TSparseArray<HHitProxy*>& GetAllHitProxies()
{
	return FHitProxyArray::Get().GetAllHitProxies();
}
