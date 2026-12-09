// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Online/OnlineIdEpicGame.h"

#include "EOSShared.h"
#include "String/HexToBytes.h"
#include "String/BytesToHex.h"

namespace UE::Online {

PRAGMA_DISABLE_DEPRECATION_WARNINGS

const uint8 OnlineIdEOSUtf8BufferLength = 32;
const uint8 OnlineIdEOSHexBufferLength = 16;

FOnlineAccountIdRegistryEpicGame::FOnlineAccountIdRegistryEpicGame(EOnlineServices Services)
	: Registry(Services)
{

}

FAccountId FOnlineAccountIdRegistryEpicGame::FindOrAddAccountId(const EOS_ProductUserId ProductUserId)
{
	if (ensure(EOS_ProductUserId_IsValid(ProductUserId)))
	{
		return Registry.FindOrAddHandle(ProductUserId);
	}
	return Registry.GetInvalidHandle();
}

FAccountId FOnlineAccountIdRegistryEpicGame::FindAccountId(const EOS_ProductUserId ProductUserId) const
{
	return Registry.FindHandle(ProductUserId);
}

EOS_ProductUserId FOnlineAccountIdRegistryEpicGame::GetProductUserId(const FAccountId& AccountId) const
{
	return Registry.FindIdValue(AccountId);
}

FString FOnlineAccountIdRegistryEpicGame::ToString(const FAccountId& AccountId) const
{
	FString Result;
	if (Registry.ValidateOnlineId(AccountId))
	{
		EOS_ProductUserId ProductUserId = Registry.FindIdValue(AccountId);
		Result = LexToString(ProductUserId);
	}
	else
	{
		check(!AccountId.IsValid()); // Check we haven't been passed a valid handle for a different EOnlineServices.
		Result = TEXT("Invalid");
	}
	return Result;
}

FString FOnlineAccountIdRegistryEpicGame::ToLogString(const FAccountId& AccountId) const
{
	return TryRedactAccountId(AccountId);
}

TArray<uint8> FOnlineAccountIdRegistryEpicGame::ToReplicationData(const FAccountId& AccountId) const
{
	TArray<uint8> ReplicationData;
	if (Registry.ValidateOnlineId(AccountId))
	{
		EOS_ProductUserId ProductUserId = Registry.FindIdValue(AccountId);
		if (ensure(EOS_ProductUserId_IsValid(ProductUserId)))
		{
			char EosBuffer[EOS_PRODUCTUSERID_MAX_LENGTH + 1] = {};
			int32 EosBufferLength = sizeof(EosBuffer);
			const EOS_EResult EosResult = EOS_ProductUserId_ToString(ProductUserId, EosBuffer, &EosBufferLength);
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

FAccountId FOnlineAccountIdRegistryEpicGame::FromReplicationData(const TArray<uint8>& ReplicationData)
{
	if (ReplicationData.Num() == OnlineIdEOSHexBufferLength)
	{
		char EosBuffer[EOS_EPICACCOUNTID_MAX_LENGTH + 1] = {};
		UE::String::BytesToHex(TConstArrayView<uint8>(ReplicationData.GetData(), OnlineIdEOSHexBufferLength), EosBuffer);
		EOS_ProductUserId ProductUserId = EOS_ProductUserId_FromString(EosBuffer);
		return FindOrAddAccountId(ProductUserId);
	}
	return Registry.GetInvalidHandle();
}

FAccountId FOnlineAccountIdRegistryEpicGame::FromStringData(const FString& StringData)
{
	const auto Utf8ProductUserId = StringCast<UTF8CHAR>(*StringData);
	EOS_ProductUserId ProductUserId = EOS_ProductUserId_FromString((const char*)Utf8ProductUserId.Get());
	return FindOrAddAccountId(ProductUserId);
}

IOnlineAccountIdRegistryEOSGS& FOnlineAccountIdRegistryEpicGame::GetRegistered(EOnlineServices Services)
{
	check(Services == EOnlineServices::Epic || Services == EOnlineServices::EpicGame);

	IOnlineAccountIdRegistry* Registry = FOnlineIdRegistryRegistry::Get().GetAccountIdRegistry(Services);
	check(Registry);
	
	return *static_cast<IOnlineAccountIdRegistryEOSGS*>(Registry);
}

PRAGMA_ENABLE_DEPRECATION_WARNINGS

FOnlineAccountIdRegistryEpicGame& FOnlineAccountIdRegistryEpicGame::GetRegistered()
{
	IOnlineAccountIdRegistry* Registry = FOnlineIdRegistryRegistry::Get().GetAccountIdRegistry(EOnlineServices::EpicGame);
	check(Registry);
	return *static_cast<FOnlineAccountIdRegistryEpicGame*>(Registry);
}

/* UE::Online */ }
