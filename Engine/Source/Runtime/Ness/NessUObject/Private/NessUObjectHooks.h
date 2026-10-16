// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Ness/NessUObjectHooksInternal.h"

#if UE_WITH_NESS

#include "NessLinker.h"
#include "NessBindUECore.h"
#include "NessUObjectLoadSave.h"
#include "NessUObjectPacketInternal.h"

class FArchive;
class UObject;

namespace UE::Ness
{

class FLoadingHooks
{
public:
	struct FState;

							~FLoadingHooks() = default;
							FLoadingHooks(FLinkerLoad& Linker, FState&& State, int64 PacketPos=-1);
							FLoadingHooks(FArchive& Loader, FState&& State);
							FLoadingHooks(FUObjectPacket InPacket, FState&& State);
							FLoadingHooks(FUObjectPacket&& InPacket, FUObjectBatch&& InBatch, FState&& State);
	bool					OnSerializeProperties(FArchive& Archive, UObject* Object);
	bool					OnSerializeObject(FArchive& Archive, UObject* Object);

	const FUObjectPacket&	GetPacket() const { return Packet; }

private:
	FUObjectPacket			Packet;
	FLinkerPropertyBatch	Properties;
	FLinkerPropertyBindings	Customs;
	FLinkerBatchLoader		BatchLoader;

private:
							FLoadingHooks() = delete;
							FLoadingHooks(const FLoadingHooks&) = delete;
							FLoadingHooks(FLoadingHooks&&) = delete;
	FLoadingHooks&			operator = (const FLoadingHooks&) = delete;
	FLoadingHooks&			operator = (FLoadingHooks&&) = delete;
};

struct FLoadingHooks::FState
{
	FLinkerLoad&							LinkerLoad;
	TPair<FSensitiveName, FSensitiveName>	NameRemap;
};

} // namespace UE::Ness

#endif // UE_WITH_NESS
