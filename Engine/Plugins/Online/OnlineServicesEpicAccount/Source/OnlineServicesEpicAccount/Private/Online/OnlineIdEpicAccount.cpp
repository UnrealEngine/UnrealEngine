// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/OnlineIdEpicAccount.h"

#include "AutoRTFM.h"
#include "EOSShared.h"
#include "Online/OnlineAccountIdRegistryEOS.h"
#include "String/HexToBytes.h"
#include "String/BytesToHex.h"

namespace UE::Online {

const uint8 OnlineIdEOSUtf8BufferLength = 32;
const uint8 OnlineIdEOSHexBufferLength = 16;

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FOnlineAccountIdRegistryEpicAccount::FOnlineAccountIdRegistryEpicAccount()
	: Registry(EOnlineServices::EpicAccount)
{

}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FAccountId FOnlineAccountIdRegistryEpicAccount::GetAccountId(const EOS_EpicAccountId EpicAccountId)
{
	EOS_Bool IsValid = EOS_FALSE; 

	// We run this open because it has no side effects and just returns a boolean yes/no.
	UE_AUTORTFM_OPEN
	{
		IsValid = EOS_EpicAccountId_IsValid(EpicAccountId);
	};

	if (ensure(IsValid))
	{
		return Registry.FindOrAddHandle(EpicAccountId);
	}
	return Registry.GetInvalidHandle();
}

EOS_EpicAccountId FOnlineAccountIdRegistryEpicAccount::GetEpicAccountId(const FAccountId& AccountId) const
{
	return Registry.FindIdValue(AccountId);
}

FString FOnlineAccountIdRegistryEpicAccount::ToString(const FAccountId& AccountId) const
{
	FString Result;
	if (Registry.ValidateOnlineId(AccountId))
	{
		EOS_EpicAccountId EpicAccountId = Registry.FindIdValue(AccountId);
		Result = LexToString(EpicAccountId);
	}
	else
	{
		check(!AccountId.IsValid()); // Check we haven't been passed a valid handle for a different EOnlineServices.
		Result = TEXT("Invalid");
	}
	return Result;
}

FString FOnlineAccountIdRegistryEpicAccount::ToLogString(const FAccountId& AccountId) const
{
	return TryRedactAccountId(AccountId);
}

TArray<uint8> FOnlineAccountIdRegistryEpicAccount::ToReplicationData(const FAccountId& AccountId) const
{
	TArray<uint8> ReplicationData;
	if (Registry.ValidateOnlineId(AccountId))
	{
		EOS_EpicAccountId EpicAccountId = Registry.FindIdValue(AccountId);
		if (ensure(EOS_EpicAccountId_IsValid(EpicAccountId)))
		{
			char EosBuffer[EOS_EPICACCOUNTID_MAX_LENGTH + 1] = {};
			int32 EosBufferLength = sizeof(EosBuffer);
			const EOS_EResult EosResult = EOS_EpicAccountId_ToString(EpicAccountId, EosBuffer, &EosBufferLength);
			if (ensure(EosResult == EOS_EResult::EOS_Success))
			{
				check(EosBufferLength - 1 == OnlineIdEOSUtf8BufferLength);
				ReplicationData.SetNumUninitialized(OnlineIdEOSHexBufferLength);
				UE::String::HexToBytes(FUtf8StringView(EosBuffer, OnlineIdEOSUtf8BufferLength), ReplicationData.GetData());
			}
		}
	}
	return ReplicationData;
}

FAccountId FOnlineAccountIdRegistryEpicAccount::FromReplicationData(const TArray<uint8>& ReplicationData)
{
	if (ReplicationData.Num() == OnlineIdEOSHexBufferLength)
	{
		char EosBuffer[EOS_EPICACCOUNTID_MAX_LENGTH + 1] = {};
		UE::String::BytesToHex(TConstArrayView<uint8>(ReplicationData.GetData(), OnlineIdEOSHexBufferLength), EosBuffer);
		EOS_EpicAccountId EpicAccountId = EOS_EpicAccountId_FromString(EosBuffer);
		return GetAccountId(EpicAccountId);
	}
	return Registry.GetInvalidHandle();
}

FAccountId FOnlineAccountIdRegistryEpicAccount::FromStringData(const FString& StringData)
{
	if (!StringData.IsEmpty())
	{
		const auto Utf8EpicAccountId = StringCast<UTF8CHAR>(*StringData);
		EOS_EpicAccountId EpicAccountId = EOS_EpicAccountId_FromString((const char*)Utf8EpicAccountId.Get());
		return GetAccountId(EpicAccountId);
	}
	return Registry.GetInvalidHandle();
}

FOnlineAccountIdRegistryEpicAccount& FOnlineAccountIdRegistryEpicAccount::GetRegistered()
{
	IOnlineAccountIdRegistry* Registry = FOnlineIdRegistryRegistry::Get().GetAccountIdRegistry(EOnlineServices::EpicAccount);
	check(Registry);
	return *static_cast<FOnlineAccountIdRegistryEpicAccount*>(Registry);
}

FAccountId CreateAccountId(const EOS_EpicAccountId EpicAccountId)
{
	return FOnlineAccountIdRegistryEpicAccount::GetRegistered().GetAccountId(EpicAccountId);
}

EOS_EpicAccountId GetEpicAccountId(const FAccountId& AccountId)
{
	const EOnlineServices ServicesType = AccountId.GetOnlineServicesType();

	if (ServicesType == EOnlineServices::EpicAccount)
	{
		return FOnlineAccountIdRegistryEpicAccount::GetRegistered().GetEpicAccountId(AccountId);
	}
	else if (ServicesType == EOnlineServices::Epic)
	{
		return FOnlineAccountIdRegistryEOS::Get().GetAccountIdData(AccountId).EpicAccountId;
	}

	return nullptr;
}

EOS_EpicAccountId GetEpicAccountIdChecked(const FAccountId& AccountId)
{
	EOS_EpicAccountId EpicAccountId = GetEpicAccountId(AccountId);
	check(EOS_EpicAccountId_IsValid(EpicAccountId) == EOS_TRUE);
	return EpicAccountId;
}

FAccountId FindAccountId(EOnlineServices Services, const EOS_EpicAccountId EpicAccountId)
{
	if (Services == EOnlineServices::EpicAccount)
	{
		return FOnlineAccountIdRegistryEpicAccount::GetRegistered().GetAccountId(EpicAccountId);
	}
	else if (Services == EOnlineServices::Epic)
	{
		return FOnlineAccountIdRegistryEOS::Get().FindAccountId(EpicAccountId);
	}

	return FAccountId();
}

FAccountId FindAccountIdChecked(EOnlineServices Services, const EOS_EpicAccountId EpicAccountId)
{
	FAccountId Result = FindAccountId(Services, EpicAccountId);
	check(Result.IsValid());
	return Result;
}

/* UE::Online */ }
