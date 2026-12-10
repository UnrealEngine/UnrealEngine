// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetasoundEnum.h"

#include "MetasoundDataTypeGetTraits.h"
#include "MetasoundPrimitives.h"
#include "Misc/ScopeRWLock.h"
#include "Misc/TransactionallySafeRWLock.h"

namespace Metasound
{
	const FName& FEnumBase::GetDataTypeName() const
	{
		return TypeDesc ? TypeDesc->TypeName : GetMetasoundDataTypeName<FEnumBase>();
	}

	const void* FEnumBase::GetDataTypeId() const
	{
		return TypeDesc ? TypeDesc->TypeId : GetMetasoundDataTypeId<FEnumBase>();
	}

	void FEnumBase::LogWarningOnFailedConversion(const FString& InValue, const TCHAR* InValueOrKey, const FEnumTypeDesc& InDesc)
	{
#if !NO_LOGGING
		// One warning per enum type, matching the per-instantiation static TEnum<> used before.
		// Kept off FEnumTypeDesc so the descriptor stays immutable static data; conversions run on
		// worker threads, so the latch has to be thread safe either way.
		//
		// Keyed on the descriptor's address, not TypeName: TEnum<> specialisations that never went
		// through DECLARE_METASOUND_ENUM leave both TypeName and TypeId unset, so every unregistered
		// type would share one entry and the first failure would silence the rest. GetTypeDesc()
		// returns a function-local static per instantiation, and FEnumBase already requires it to
		// outlive the value, so the address is a stable per-type key.
		static FTransactionallySafeRWLock WarnedLock;
		static TSet<const FEnumTypeDesc*> WarnedTypes;
		{
			UE::TReadScopeLock ReadLock(WarnedLock);
			if (WarnedTypes.Contains(&InDesc))
			{
				return;
			}
		}
		{
			UE::TWriteScopeLock WriteLock(WarnedLock);
			bool bAlreadyWarned = false;
			WarnedTypes.Add(&InDesc, &bAlreadyWarned);
			if (bAlreadyWarned)
			{
				return;
			}
		}

		TArray<FString> ValueStrings;
		Algo::Transform(InDesc.Entries, ValueStrings, [](const FEnumEntry& Entry) { return FString::Printf(TEXT("{%s,%d}"), *Entry.Name.ToString(), Entry.Value); });

		// TypeName is None for a TEnum<> that was never registered as a data type.
		const FString TypeLabel = InDesc.TypeName.IsNone() ? TEXT("<unregistered>") : InDesc.TypeName.ToString();

		UE_LOGF(LogMetaSound, Warning,
			"Cannot create valid enum '%ls' from %ls '%ls', falling back to default '%d'.\nPossible KVP:\n%ls",
			*TypeLabel,
			InValueOrKey,
			*InValue,
			InDesc.DefaultValue,
			*FString::Join(ValueStrings, TEXT("\n, ")));
#endif // !NO_LOGGING
	}
}
