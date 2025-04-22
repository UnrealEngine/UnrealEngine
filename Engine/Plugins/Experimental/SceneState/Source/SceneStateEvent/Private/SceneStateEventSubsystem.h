// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Subsystems/EngineSubsystem.h"
#include "Templates/FunctionFwd.h"
#include "SceneStateEventSubsystem.generated.h"

class USceneStateEventStream;

UCLASS()
class USceneStateEventSubsystem : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	static USceneStateEventSubsystem* Get();

	void RegisterEventStream(USceneStateEventStream* InEventStream);

	void UnregisterEventStream(USceneStateEventStream* InEventStream);

	void ForEachEventStream(TFunctionRef<void(USceneStateEventStream&)> InCallable);

private:
	UPROPERTY()
	TArray<TObjectPtr<USceneStateEventStream>> EventStreams;
};
