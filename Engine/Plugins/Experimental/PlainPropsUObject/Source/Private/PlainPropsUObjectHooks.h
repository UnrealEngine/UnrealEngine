// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if __has_include("Serialization/SerializationHooksInternal.h")
#	include "Serialization/SerializationHooksInternal.h"
#	if defined(USE_SERIALIZE_HOOKS)
#		define PP_WITH_ENGINE_HOOKS 1
#	else
#		define PP_WITH_ENGINE_HOOKS 0
#	endif
#endif

#if !defined(PP_WITH_ENGINE_HOOKS)
#	define PP_WITH_ENGINE_HOOKS 0
#endif

#if PP_WITH_ENGINE_HOOKS

#include "PlainPropsLinker.h"
#include "PlainPropsUObjectLoadSave.h"
#include "PlainPropsUeCoreBindings.h"

#include <atomic>

class FArchive;
class UObject;

namespace PlainProps::UE
{

class FLoadingHooks
{
public:
	static inline std::atomic<uint32> PackageCount = 0;
	static inline std::atomic<uint32> ObjectCount = 0;

							FLoadingHooks();
	bool					IsDone() const { return Num == ExpectNum; }
	void					OnBegin(FArchive& LinkerLoad, TPair<FSensitiveName, FSensitiveName> NameRemap, TArray<FText>&& Texts);
	bool					OnSerializeProperties(FArchive& Archive, UObject* Object);
	bool					OnSerializeObject(FArchive& Archive, UObject* Object);
	void					OnEnd();

	const FUObjectPacket&	GetPacket() const { return Packet; }

private:
	void					SerializeImpl(FArchive& Archive, UObject* Object);
	FUObjectPacket			Packet;
	FLinkerPropertyBatch	Properties;
	FLinkerPropertyBindings	Customs;
	FBatchLoader			BatchLoader;
	uint32					ExpectNum = 0;
	uint32					Num = 0;
};

} // namespace PlainProps::UE

#endif // PP_WITH_ENGINE_HOOKS
