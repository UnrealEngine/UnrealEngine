// Copyright Epic Games, Inc. All Rights Reserved.

#include "StateTreeInstanceContainer.h"
#include "StateTreeInstanceDataHelpers.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(StateTreeInstanceContainer)

namespace UE::StateTree::InstanceData
{

void FInstanceContainer::Init(TNotNull<UObject*> InOwner, TConstArrayView<FInstancedStruct> InStructs, FAddArgs Args)
{
	//Private::AppendToInstanceStructContainer(InstanceStructs, InOwner, InStructs, Args.bDuplicateWrappedObject);
}

void FInstanceContainer::Init(TNotNull<UObject*> InOwner, TConstArrayView<FConstStructView> InStructs, FAddArgs Args)
{
	//Private::AppendToInstanceStructContainer(InstanceStructs, InOwner, InStructs, Args.bDuplicateWrappedObject);
}

bool FInstanceContainer::AreAllInstancesValid() const
{
	//return Private::AreAllInstancesValid(InstanceStructs);
	return true;
}

} // namespace UE::StateTree::InstanceData
