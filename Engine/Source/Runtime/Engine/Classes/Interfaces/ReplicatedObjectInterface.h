// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "Templates/SubclassOf.h"
#include "Templates/Casts.h"
#include "UObject/Interface.h"
#include "ReplicatedObjectInterface.generated.h"

/** Interface for custom replicated objects. WARNING: Experimental. This interface may change or be removed without notice. **/
UINTERFACE(MinimalApi, Experimental, meta = (CannotImplementInterfaceInBlueprint))
class UReplicatedObjectInterface : public UInterface
{
	GENERATED_UINTERFACE_BODY()
};

class IReplicatedObjectInterface
{
	GENERATED_IINTERFACE_BODY()

	ENGINE_API virtual bool ShouldClientDestroyWhenNotRelevant() { return false; }
	ENGINE_API virtual void OnLostRelevancy() {}
	ENGINE_API virtual bool IsStaticReplicator() { return false; }
};



