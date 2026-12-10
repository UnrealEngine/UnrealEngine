// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Interface.h"
#include "MovieSceneObjectBindingID.h"
#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "MovieSceneSequencePlayer.h"
#endif
#include "MovieSceneBindingEventReceiverInterface.generated.h"


class UMovieSceneSequence;
class UMovieSceneSequencePlayer;
class IPropertyHandle;
class FStructOnScope;
struct FMovieSceneObjectBindingID;


/** Interface for objects to implement used by the binding lifetime track to provide events when sequnecer activates or deactivates a binding.  */
UINTERFACE(MinimalAPI)
class UMovieSceneBindingEventReceiverInterface
	: public UInterface
{
public:
	GENERATED_BODY()
};

class IMovieSceneBindingEventReceiverInterface
{
public:
	GENERATED_BODY()

	UFUNCTION(BlueprintNativeEvent, CallInEditor)
	void OnObjectBoundBySequencer(UMovieSceneSequencePlayer* Player, FMovieSceneObjectBindingID BindingID);
	MOVIESCENE_API virtual void OnObjectBoundBySequencer_Implementation(UMovieSceneSequencePlayer* Player, FMovieSceneObjectBindingID BindingID);

	UFUNCTION(BlueprintNativeEvent, CallInEditor)
	void OnObjectUnboundBySequencer(UMovieSceneSequencePlayer* Player, FMovieSceneObjectBindingID BindingID);
	MOVIESCENE_API virtual void OnObjectUnboundBySequencer_Implementation(UMovieSceneSequencePlayer* Player, FMovieSceneObjectBindingID BindingID);
};
