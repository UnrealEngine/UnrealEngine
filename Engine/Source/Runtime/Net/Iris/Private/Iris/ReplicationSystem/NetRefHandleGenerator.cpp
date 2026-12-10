// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Iris/ReplicationSystem/NetRefHandleGenerator.h"
#include "Iris/Core/BitTwiddling.h"
#include "Iris/Core/IrisLog.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Iris/ReplicationSystem/NetRefHandleManager.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "HAL/IConsoleManager.h"

static FAutoConsoleCommand NetIrisPrintGeneratedNetRefHandle(
	TEXT("Net.Iris.PrintGeneratedNetRefHandle"), 
	TEXT("Print the internal NetRefHandle representation from each replication system NetRefHandle generator."),
	FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
	{
		using namespace UE::Net;
		using namespace UE::Net::Private;

		if (Args.Num() > 0)
		{
			uint64 Id = 0;
			LexFromString(Id, *Args[0]);
			FNetRefHandle Handle = FNetRefHandleManager::MakeNetRefHandleFromId(Id);

			for (UReplicationSystem* ReplicationSystem : FReplicationSystemFactory::GetAllReplicationSystems())
			{
				if (ReplicationSystem)
				{
					if (const UNetRefHandleGenerator* NetRefHandleGenerator = ReplicationSystem->GetNetRefHandleGenerator())
					{
						UE_LOGF(LogIris, Display, "NetRefHandle %llu in replication system %ls: %ls", Id, *ReplicationSystem->GetName(), *NetRefHandleGenerator->ToString(Handle));
					}
				}
			}
		}
		else
		{
			UE_LOGF(LogIris, Warning, "Missing NetRefHandle id from Net.Iris.PrintGeneratedNetRefHandle!");
		}
	}));

void URemoteObjectNetRefHandleGenerator::Bind(UE::Net::FNetRefHandleGeneratorBindParams& Params)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	if (ensure(Params.ObjectToNetRefHandleSerial))
	{
		Params.ObjectToNetRefHandleSerial->BindLambda([](const TObjectPtr<const UObject>& ObjectPtr)
		{
			if (!ObjectPtr)
			{
				return 0ULL;
			}

			const FRemoteObjectId RemoteObjectId = ObjectPtr.GetRemoteId();
			const uint64 RemoteObjectIdValue = RemoteObjectId.GetIdNumber();

			// Shift away the reserved bits in FRemoteObjectId so we're just left with the server id and serial number
			// which will be embedded in the NetRefHandle serial.
			const uint64 Serial = (RemoteObjectIdValue >> REMOTE_OBJECT_RESERVED_BIT_SIZE);

			UE_LOGF(LogIris, Verbose, "URemoteObjectNetRefHandleGenerator: Mapping FNetRefHandle from FRemoteObjectId for object %ls", *ObjectPtr->GetName());

			return Serial;
		});
	}

	if (ensure(Params.NetRefHandleSerialToObject))
	{
		Params.NetRefHandleSerialToObject->BindLambda([](const uint64 Serial)
		{
			// Shift left to made room for the reserved bits on FRemoteObjectId.
			const uint64 RemoteObjectIdValue = (Serial << REMOTE_OBJECT_RESERVED_BIT_SIZE);
			const FRemoteObjectId RemoteObjectId = FRemoteObjectId::CreateFromInt(RemoteObjectIdValue).GetLocalized();

			return TObjectPtr<UObject>(FObjectPtr(RemoteObjectId));
		});
	}
#else
	// Leaving the delegates unbound falls back to incremental NetRefHandle serials.
	UE_LOGF(LogIris, Warning, "URemoteObjectNetRefHandleGenerator: Requires UE_WITH_REMOTE_OBJECT_HANDLE to be defined. Falling back to incremental FNetRefHandle serials.");
#endif
}

FString URemoteObjectNetRefHandleGenerator::ToString(const UE::Net::FNetRefHandle Handle) const
{
	FRemoteObjectId RemoteObjectId = FRemoteObjectId::CreateFromInt(Handle.GetSerial() << REMOTE_OBJECT_RESERVED_BIT_SIZE);
	return RemoteObjectId.ToString();
}

void UMultiServerNetRefHandleGenerator::Bind(UE::Net::FNetRefHandleGeneratorBindParams& Params)
{
	NextSerial = InitialSerial;

	const uint64 LocalNumServerIdBits = NumServerIdBits;
	const uint32 LocalServerId = ServerId;

	if (LocalNumServerIdBits <= 0 || NumServerIdBits >= UE_NET_IRIS_NETREFHANDLE_SERIAL_SIZE)
	{
		UE_LOGF(LogIris, Error, "UMultiServerNetRefHandleGenerator: An invalid value of NumServerIdBits was provided.");
		return;
	}

	const uint64 NumSerialBits = UE_NET_IRIS_NETREFHANDLE_SERIAL_SIZE - NumServerIdBits;
	if (NumSerialBits <= 0)
	{
		UE_LOGF(LogIris, Error, "UMultiServerNetRefHandleGenerator: No space has been reserved for the serial number.")
		return;
	}

	check(UE_NET_IRIS_NETREFHANDLE_SERIAL_SIZE <= 64);
	check(LocalNumServerIdBits + NumSerialBits == UE_NET_IRIS_NETREFHANDLE_SERIAL_SIZE);

	const uint64 LargestServerId = UE::Net::LargestBitValueForBits(LocalNumServerIdBits);
	const uint64 LargestSerial = UE::Net::LargestBitValueForBits(NumSerialBits);

	if (!ensureMsgf(ServerId < LargestServerId, TEXT("UMultiServerNetRefHandleGenerator: The server id %u is larger than the largest supported value of %llu"), ServerId, LargestServerId))
	{
		return;
	}

	UE_LOGF(LogIris, Log, "UMultiServerNetRefHandleGenerator: ServerId=%u NumServerIdBits=%llu InitialSerial=%llu", ServerId, LocalNumServerIdBits, NextSerial);

	if (ensure(Params.ObjectToNetRefHandleSerial))
	{
		Params.ObjectToNetRefHandleSerial->BindLambda([this, LargestSerial, LocalNumServerIdBits, LocalServerId](const TObjectPtr<const UObject>& ObjectPtr)
		{
			const uint64 Serial = NextSerial;

			if (!ensureMsgf(Serial < LargestSerial, TEXT("UMultiServerNetRefHandleGenerator: The serial %llu is larger than the largest supported value of %llu"), Serial, LargestSerial))
			{
				// This is equivelant to FNetRefHandle::GetInvalid().
				return 0ULL;
			}

			NextSerial++;

			const uint64 FinalNetRefHandleSerial = (Serial << LocalNumServerIdBits) | LocalServerId;

			UE_LOGF(LogIris, Verbose, "UMultiServerNetRefHandleGenerator: Assigning FNetRefHandle serial %llu (ServerId=%u Serial=%llu) for object %ls", 
				FinalNetRefHandleSerial,
				LocalServerId,
				Serial,
				*GetNameSafe(ObjectPtr));

			return FinalNetRefHandleSerial;
		});
	}
}

FString UMultiServerNetRefHandleGenerator::ToString(const UE::Net::FNetRefHandle Handle) const
{
	return FString::Printf(TEXT("%llu"), Handle.GetId());
}
