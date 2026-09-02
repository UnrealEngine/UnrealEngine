// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AutoRTFM/Defines.h"
#include "Containers/Array.h"
#include "Templates/Tuple.h"
#include "UObject/WeakObjectPtr.h"
#include "VerseVM/VVMGlobalHeapCensusRoot.h"
#include "VerseVM/VVMWeakBarrier.h"

class FMapProperty;
class UObject;

namespace Verse
{
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
struct FRunningContext;
struct VRef;
#endif

/// Tracks global weak_map(session, t) vars in a central location so they can be cleared between rounds.
class AUTORTFM_DISABLE FSession
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	: public FGlobalHeapCensusRoot
#endif
{
public:
	FSession() = default;
	FSession(const FSession&) = delete;
	FSession& operator=(const FSession&) = delete;

	AUTORTFM_ENABLE COREUOBJECT_API static FSession& GetSession();

	AUTORTFM_ENABLE COREUOBJECT_API void ResetWeakMaps();

#if WITH_VERSE_BPVM
	COREUOBJECT_API void AddSessionMap(const FMapProperty*, UObject* Container);
#endif
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	COREUOBJECT_API void AddSessionMap(FRunningContext Context, VRef& SessionMap);
	void ConductCensus() override;
#endif

private:
#if WITH_VERSE_BPVM
	TArray<TPair<const FMapProperty*, FWeakObjectPtr>> SessionMapReferences;
#endif
#if WITH_VERSE_VM || defined(__INTELLISENSE__)
	UE::FMutex CensusMutex;
	TArray<TWeakBarrier<VRef>> SessionMapVRefs;
#endif
};
} // namespace Verse
