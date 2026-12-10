// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundPolymorphic.h"

#include "Misc/ScopeRWLock.h"

namespace Metasound
{
	FPolyRegistry& FPolyRegistry::Get()
	{
		static FPolyRegistry Instance;
		return Instance;
	}

	void FPolyRegistry::Register(const FPolyTypeInfo& Info)
	{
		UE::TWriteScopeLock WriteLock(Lock);

		// Walked without re-taking the lock we are already holding: the RW lock is not reentrant,
		// so going through IsChildOf here would deadlock against ourselves.
		checkf(!IsChildOfNoLock(Info.BaseTypeName, Info.TypeName),
			TEXT("Polymorphic type '%s' would introduce a cycle: its base '%s' already derives from it."),
			*Info.TypeName.ToString(), *Info.BaseTypeName.ToString());

		Map.Add(Info.TypeName, Info);
	}

	void FPolyRegistry::Unregister(const FPolyTypeInfo& Info)
	{
		UE::TWriteScopeLock WriteLock(Lock);
		Map.Remove(Info.TypeName);
	}

	bool FPolyRegistry::Find(const FName Type, FPolyTypeInfo& OutInfo) const
	{
		UE::TReadScopeLock ReadLock(Lock);
		if (const FPolyTypeInfo* Found = Map.Find(Type))
		{
			OutInfo = *Found;
			return true;
		}
		return false;
	}

	void FPolyRegistry::GetAllRegisteredTypes(TArray<FPolyTypeInfo>& Out) const
	{
		UE::TReadScopeLock ReadLock(Lock);
		Map.GenerateValueArray(Out);
	}

	bool FPolyRegistry::IsChildOf(const FName InDataType, const FName InPotentialBase) const
	{
		if (InDataType == NAME_None)
		{
			return false;
		}

		// Binding a pin to its own type is the common case and needs no registry access at all.
		if (InDataType == InPotentialBase)
		{
			return true;
		}

		UE::TReadScopeLock ReadLock(Lock);
		return IsChildOfNoLock(InDataType, InPotentialBase);
	}

	bool FPolyRegistry::IsChildOfNoLock(const FName InDataType, const FName InPotentialBase) const
	{
		// A chain cannot legitimately visit more types than are registered, so this doubles as a
		// cycle guard. Spinning here would hold the read lock and starve every writer, and base
		// names can come from data: see the Cat schemas loaded out of JSON.
		//
		// One more than the entry count: the base being looked for needs a comparison but not a
		// map entry, and a hierarchy root's base is never registered.
		int32 StepsRemaining = Map.Num() + 1;
		for (FName i = InDataType; i != NAME_None && StepsRemaining-- > 0; )
		{
			if (i == InPotentialBase)
			{
				return true;
			}
			const FPolyTypeInfo* Info = Map.Find(i);
			if (!Info || !Info->bIsPolymorphic)
			{
				return false;
			}
			i = Info->BaseTypeName;
		}
		return false;
	}

	bool IsChildOfByName(const FName InDataType, const FName InPotentialBase)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return FPolyRegistry::Get().IsChildOf(InDataType, InPotentialBase);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}

	bool IsCastable(const FName InType, const FName InPotentialBase)
	{
		PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		return IsChildOfByName(InType, InPotentialBase);
		PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
	}
}
