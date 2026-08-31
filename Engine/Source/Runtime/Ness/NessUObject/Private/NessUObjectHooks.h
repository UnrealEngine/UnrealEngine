// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Ness/NessUObjectHooksInternal.h"

#if UE_WITH_NESS

#include "NessLinker.h"
#include "NessUObjectLoadSave.h"
#include "NessUeCoreBindings.h"

#include <atomic>

class FArchive;
class UObject;

namespace UE::Ness
{

class FLoadingHooks
{
public:
	static inline std::atomic<uint32> PackageCount = 0;
	static inline std::atomic<uint32> ObjectCount = 0;
	static inline std::atomic<uint32> SkippedCount = 0;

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
	bool					SerializeImpl(UObject* Object);
	FUObjectPacket			Packet;
	FLinkerPropertyBatch	Properties;
	FLinkerPropertyBindings	Customs;
	FBatchLoader			BatchLoader;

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
