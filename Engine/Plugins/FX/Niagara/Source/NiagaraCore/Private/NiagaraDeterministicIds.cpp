// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NiagaraDeterministicIds.h"

#if WITH_EDITORONLY_DATA

#include "CoreGlobals.h"
#include "Misc/StringBuilder.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectThreadContext.h"

namespace UE::Niagara::DeterministicIds
{
	namespace Private
	{
		static thread_local int32 LoadFixupDepth = 0;
		static thread_local int32 SavedDataFixupDepth = 0;
		static thread_local FName MergeCopyName;

		static bool IsRebuildingSavedData(const UObject& Owner)
		{
			return SavedDataFixupDepth > 0 || FUObjectThreadContext::Get().IsRoutingPostLoad || Owner.HasAnyFlags(RF_NeedLoad);
		}

		static bool IsInMergeCopy(const UObject& Owner)
		{
			if (MergeCopyName.IsNone())
			{
				return false;
			}

			const UPackage* TransientPackage = GetTransientPackage();
			const UObject* Object = &Owner;
			while (Object->GetOuter() != nullptr && Object->GetOuter() != TransientPackage)
			{
				Object = Object->GetOuter();
			}
			return Object->GetOuter() == TransientPackage && Object->GetFName() == MergeCopyName;
		}
	}

	bool CanDeriveId(const UObject* Owner)
	{
		if (Owner == nullptr)
		{
			return false;
		}

		const UPackage* Package = Owner->GetPackage();
		if (Package == nullptr)
		{
			return false;
		}
		if (Package == GetTransientPackage())
		{
			if (!Private::IsInMergeCopy(*Owner))
			{
				return false;
			}
		}
		else if (Package->HasAnyFlags(RF_Transient))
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

	FMergeCopyScope::FMergeCopyScope(const UObject& Emitter, const FGuid& Version)
		: PreviousCopyName(Private::MergeCopyName)
	{
		TStringBuilder<256> Key;
		Emitter.GetPathName(nullptr, Key);
		Key << TEXT("|MergeCopy|") << Version;
		CopyName = FName(*WriteToString<64>(TEXT("NiagaraMergeCopy_"), FGuid::NewDeterministicGuid(Key.ToView()).ToString(EGuidFormats::Digits)));
		Private::MergeCopyName = CopyName;
	}

	FMergeCopyScope::~FMergeCopyScope()
	{
		Private::MergeCopyName = PreviousCopyName;
	}

	FName FMergeCopyScope::ReserveCopyName() const
	{
		UPackage* TransientPackage = GetTransientPackage();
		if (UObject* OlderCopy = StaticFindObjectFast(nullptr, TransientPackage, CopyName))
		{
			OlderCopy->Rename(nullptr, TransientPackage, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
		}
		return CopyName;
	}
}

#endif // WITH_EDITORONLY_DATA
