// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "StateStreamTypeId.h"
#include "Templates/Function.h"

#define UE_API STATESTREAM_API

namespace UE::StateStream
{
class IStateStream;
}

namespace UE::StateStream::Private
{

/** Static declaration of one state stream type, made with STATESTREAM_CREATOR_INSTANCE. The manager creates
 *  the stream when a consumer first subscribes to it, so a stream nobody reads is never produced. */
class FStateStreamCreator
{
public:
	/** Allocates the stream with new; the manager takes ownership (see FStateStreamManager::RegisterStateStream). */
	using FCreateFunction = TFunction<IStateStream*()>;

	/** Resolves the lane on use, since calling GetProducerTypeId from a global's constructor has no init order. */
	using FGetProducerTypeIdFunction = uint32 (*)();

	UE_API FStateStreamCreator(uint32 Id, FGetProducerTypeIdFunction InGetProducerTypeIdFunc, FCreateFunction&& InCreateFunction);
	UE_API ~FStateStreamCreator();

	/** Create the stream declared with StreamId, or return null when none is. */
	UE_API static IStateStream* CreateStateStream(uint32 StreamId);

	/** Lane the stream declared with StreamId belongs to. False when none is declared. */
	[[nodiscard]] UE_API static bool FindDeclaredLaneId(uint32 StreamId, uint32& OutLaneId);

	/** Ids of the streams declared for LaneId, in id order. */
	UE_API static void GetDeclaredStreamIds(uint32 LaneId, TArray<uint32>& OutStreamIds);

private:
	FStateStreamCreator(const FStateStreamCreator&) = delete;
	FStateStreamCreator& operator=(const FStateStreamCreator&) = delete;

	FCreateFunction CreateFunction;

	FGetProducerTypeIdFunction GetProducerTypeIdFunc;

	/** Creators sorted by Id, so a lane's declared streams list in id order whatever the static init order. */
	static FStateStreamCreator* First;
	FStateStreamCreator* Next;
	FStateStreamCreator* Prev;

	uint32 Id;
};

}

/** Declare ImplName as a stream written by the ProducerType producer. ProducerType is any empty struct, e.g.
 *  FGameProducerType in Engine. ImplName provides static uint32 GetStaticStreamId(), callable during static init. */
#define STATESTREAM_CREATOR_INSTANCE(ImplName, ProducerType) \
	UE::StateStream::Private::FStateStreamCreator ImplName##Creator(ImplName::GetStaticStreamId(), \
		[]() -> uint32 { return UE::StateStream::GetProducerTypeId<ProducerType>(); }, \
		[]() -> UE::StateStream::IStateStream* { return new ImplName(); });

#undef UE_API
