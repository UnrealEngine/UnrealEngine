// Copyright Epic Games, Inc. All Rights Reserved.

#include "NiagaraDeterministicIds.h"

#if WITH_EDITORONLY_DATA

#include "CoreGlobals.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"

namespace UE::Niagara::DeterministicIds
{
	namespace Private
	{
		static thread_local int32 LoadFixupDepth = 0;
		static thread_local int32 SavedDataFixupDepth = 0;

		static bool IsRebuildingSavedData(const UObject& Owner)
		{
			return SavedDataFixupDepth > 0 || FUObjectThreadContext::Get().IsRoutingPostLoad || Owner.HasAnyFlags(RF_NeedLoad);
		}
	}

	bool CanDeriveId(const UObject* Owner)
	{
		if (Owner == nullptr)
		{
			return false;
		}

		const UPackage* Package = Owner->GetPackage();
		if (Package == nullptr || Package == GetTransientPackage() || Package->HasAnyFlags(RF_Transient))
		{
			return false;
		}

		// An open transaction means a user edit, unless the asset is being loaded or duplicated inside it.
		return !IsInGameThread() || GUndo == nullptr || Private::IsRebuildingSavedData(*Owner);
	}

	bool IsLoadFixup()
	{
		return Private::LoadFixupDepth > 0 || FUObjectThreadContext::Get().IsRoutingPostLoad;
	}

	bool IsEnabled(const UObject* Owner)
	{
		return CanDeriveId(Owner) && IsLoadFixup();
	}

	FLoadFixupScope::FLoadFixupScope(ELoadFixupSource InSource)
		: Source(InSource)
	{
		++Private::LoadFixupDepth;
		if (Source == ELoadFixupSource::SavedData)
		{
			++Private::SavedDataFixupDepth;
		}
	}

	FLoadFixupScope::~FLoadFixupScope()
	{
		--Private::LoadFixupDepth;
		if (Source == ELoadFixupSource::SavedData)
		{
			--Private::SavedDataFixupDepth;
		}
	}
}

#endif // WITH_EDITORONLY_DATA
