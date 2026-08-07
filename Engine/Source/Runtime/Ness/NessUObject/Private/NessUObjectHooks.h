// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if __has_include("Serialization/SerializationHooksInternal.h")
#	include "Serialization/SerializationHooksInternal.h"
#	if defined(USE_SERIALIZE_HOOKS)
#		define NESS_WITH_ENGINE_HOOKS 1
#	else
#		define NESS_WITH_ENGINE_HOOKS 0
#	endif
#endif

#if !defined(NESS_WITH_ENGINE_HOOKS)
#	define NESS_WITH_ENGINE_HOOKS 0
#endif

#if NESS_WITH_ENGINE_HOOKS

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
	bool					IsDone() const { return Num == ExpectNum; }
	bool					OnSerializeProperties(FArchive& Archive, UObject* Object);
	bool					OnSerializeObject(FArchive& Archive, UObject* Object);

	const FUObjectPacket&	GetPacket() const { return Packet; }

private:
	bool					SerializeImpl(UObject* Object);
	FUObjectPacket			Packet;
	FLinkerPropertyBatch	Properties;
	FLinkerPropertyBindings	Customs;
	FBatchLoader			BatchLoader;
	uint32					ExpectNum = 0;
	uint32					Num = 0;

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

#endif // NESS_WITH_ENGINE_HOOKS
