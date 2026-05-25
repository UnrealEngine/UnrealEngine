// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassCharacterBubble.h"

#include "Net/UnrealNetwork.h"
#include "MassExecutionContext.h"

#if UE_REPLICATION_COMPILE_CLIENT_CODE
void FMassCharacterClientBubbleHandler::PostReplicatedAdd(const TArrayView<int32> AddedIndices, int32 FinalSize)
{
	FDataHandlerPack HandlerPack;
	PostReplicatedAddHelper(AddedIndices, HandlerPack);
}
#endif //UE_REPLICATION_COMPILE_CLIENT_CODE

#if UE_REPLICATION_COMPILE_CLIENT_CODE
void FMassCharacterClientBubbleHandler::PostReplicatedChange(const TArrayView<int32> ChangedIndices, int32 FinalSize)
{
	FDataHandlerPack HandlerPack;
	PostReplicatedChangeHelper(ChangedIndices, HandlerPack);
}
#endif //UE_REPLICATION_COMPILE_CLIENT_CODE

#if UE_REPLICATION_COMPILE_CLIENT_CODE
void FMassCharacterClientBubbleHandler::PostReplicatedChangeEntity(const FMassEntityView& EntityView, const FReplicatedCharacterAgent& Item) const
{
	FDataHandlerPack HandlerPack;
	HandlerPack.SetModifiedEntityData(EntityView, Item);
}
#endif // UE_REPLICATION_COMPILE_CLIENT_CODE

AMassCharacterClientBubbleInfo::AMassCharacterClientBubbleInfo(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	Serializers.Add(&CharacterSerializer);
	bAlwaysRelevant = true;
}

void AMassCharacterClientBubbleInfo::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams SharedParams;
	SharedParams.bIsPushBased = true;

	// Technically, this doesn't need to be PushModel based because it's a FastArray and they ignore it.
	DOREPLIFETIME_WITH_PARAMS_FAST(AMassCharacterClientBubbleInfo, CharacterSerializer, SharedParams);
}
