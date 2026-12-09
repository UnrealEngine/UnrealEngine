// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Online/NboSerializer.h"

#include "Online/Auth.h"
#include "Online/LobbiesEpicGame.h"
#include "Online/OnlineIdEpicGame.h"
#include "Online/SessionsEpicGame.h"
#include "Online/CoreOnline.h"
#include "Online/NboSerializerCommonSvc.h"

/**
 * Serializes data in network byte order form into a buffer
 */
namespace UE::Online {

namespace NboSerializerEpicGameSvc {

/** NboSerializeToBuffer methods */

inline void SerializeToBuffer(FNboSerializeToBuffer& Ar, const EOnlineServices ServicesType)
{
	Ar << (__underlying_type(EOnlineServices))ServicesType;
}

inline void SerializeToBuffer(FNboSerializeToBuffer& Ar, const FAccountId& UniqueId)
{
	const TArray<uint8> Data = FOnlineAccountIdRegistryEpicGame::GetRegistered(UniqueId.GetOnlineServicesType()).ToReplicationData(UniqueId);

	SerializeToBuffer(Ar, UniqueId.GetOnlineServicesType());

	Ar << Data.Num();
	Ar.WriteBinary(Data.GetData(), Data.Num());
}

inline void SerializeToBuffer(FNboSerializeToBuffer& Ar, const FOnlineSessionId& SessionId)
{
	const TArray<uint8> Data = FOnlineSessionIdRegistryEpicGame::GetRegistered(SessionId.GetOnlineServicesType()).ToReplicationData(SessionId);

	SerializeToBuffer(Ar, SessionId.GetOnlineServicesType());

	Ar << Data.Num();
	Ar.WriteBinary(Data.GetData(), Data.Num());
}

inline void SerializeToBuffer(FNboSerializeToBuffer& Packet, const FSessionMemberIdsSet& SessionMembersSet)
{
	Packet << SessionMembersSet.Num();
	
	for (const FAccountId& SessionMember : SessionMembersSet)
	{
		SerializeToBuffer(Packet, SessionMember);
	}
}

/** NboSerializeFromBuffer methods */

inline void SerializeFromBuffer(FNboSerializeFromBuffer& Ar, EOnlineServices& ServicesType)
{
	using UnderlyingType = __underlying_type(EOnlineServices);
	UnderlyingType Value;
	Ar >> Value;

	ServicesType = (EOnlineServices)Value;
}

inline void SerializeFromBuffer(FNboSerializeFromBuffer& Ar, FAccountId& UniqueId)
{
	EOnlineServices ServicesType;
	SerializeFromBuffer(Ar, ServicesType);

	int32 Size;
	Ar >> Size;

	TArray<uint8> Data;
	Ar.ReadBinaryArray(Data, Size);

	UniqueId = FOnlineAccountIdRegistryEpicGame::GetRegistered(ServicesType).FromReplicationData(Data);
}

inline void SerializeFromBuffer(FNboSerializeFromBuffer& Ar, FOnlineSessionId& SessionId)
{
	EOnlineServices ServicesType;
	SerializeFromBuffer(Ar, ServicesType);

	int32 Size;
	Ar >> Size;

	TArray<uint8> Data;
	Ar.ReadBinaryArray(Data, Size);

	SessionId = FOnlineSessionIdRegistryEpicGame::GetRegistered(ServicesType).FromReplicationData(Data);
}

inline void SerializeFromBuffer(FNboSerializeFromBuffer& Packet, FSessionMemberIdsSet& SessionMembersSet)
{
	int32 NumEntries = 0;
	Packet >> NumEntries;

	for (int32 Index = 0; Index < NumEntries; ++Index)
	{
		FAccountId Key;
		SerializeFromBuffer(Packet, Key);

		SessionMembersSet.Emplace(Key);
	}
}

/* NboSerializerNullSvc */ }

/* UE::Online */ }