// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "VerseVM/VVMSession.h"
#include "Async/UniqueLock.h"
#include "UObject/UnrealType.h"
#include "VerseVM/Inline/VVMMapInline.h"
#include "VerseVM/Inline/VVMRefInline.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMMap.h"
#include "VerseVM/VVMNeverDestroyed.h"
#include "VerseVM/VVMRef.h"

namespace Verse
{
FSession& FSession::GetSession()
{
#if WITH_VERSE_BPVM
	static FSession Session;
	return Session;
#endif
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	static TNeverDestroyed<FSession> Session;
	return Session.Get();
#endif
}

void FSession::ResetWeakMaps()
{
#if WITH_VERSE_BPVM
	SessionMapReferences.RemoveAllSwap([](auto&& Arg) { return !Arg.Value.IsValid(); });
	for (auto& MapReference : SessionMapReferences)
	{
		const FMapProperty* Property = MapReference.Key;
		UObject* Container = MapReference.Value.Get();
		check(Container);
		Property->DestroyValue_InContainer(Container);
		Property->InitializeValue_InContainer(Container);
	}
#endif
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	// TODO(SOL-9966): Does this need to be made transactional, or can AFortMinigame be AUTORTFM_DISABLE?
	AutoRTFM::Open([this] {
		FRunningContext Context = FRunningContextPromise();
		UE::TUniqueLock Lock(CensusMutex);
		for (TWeakBarrier<VRef>& MapReference : SessionMapVRefs)
		{
			if (VRef* Ref = MapReference.Get(Context))
			{
				// set to an empty map to 'reset'. There shouldn't be meaningful initializers for session vars at the module scope to worry about...
				Ref->Set(Context, VMapBase::New<VMutableMap>(Context));
			}
		}
	});
#endif
}

#if WITH_VERSE_BPVM
void FSession::AddSessionMap(const FMapProperty* Property, UObject* Container)
{
	SessionMapReferences.Emplace(Property, Container);
}
#endif
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
void FSession::AddSessionMap(VRef& SessionMap)
{
	UE::TUniqueLock Lock(CensusMutex);
	SessionMapVRefs.Emplace(TWeakBarrier<VRef>(SessionMap));
}

void FSession::ConductCensus()
{
	UE::TUniqueLock Lock(CensusMutex);
	for (TArray<TWeakBarrier<VRef>>::TIterator Iter = SessionMapVRefs.CreateIterator(); Iter; ++Iter)
	{
		if (Iter->ClearWeakDuringCensus())
		{
			Iter.RemoveCurrent();
		}
	}
}
#endif
} // namespace Verse
