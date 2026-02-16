// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneStateEnums.h"
#include "StructUtils/PropertyBag.h"
#include "SceneStateInstance.generated.h"

#define UE_API SCENESTATE_API

/** Instance data of a State */
USTRUCT()
struct FSceneStateInstance
{
	GENERATED_BODY()

PRAGMA_DISABLE_DEPRECATION_WARNINGS
	UE_API FSceneStateInstance();
	FSceneStateInstance(const FSceneStateInstance&) = default;
	FSceneStateInstance(FSceneStateInstance&&) = default;
	FSceneStateInstance& operator=(const FSceneStateInstance&) = default;
	FSceneStateInstance& operator=(FSceneStateInstance&&) = default;
PRAGMA_ENABLE_DEPRECATION_WARNINGS

	UE_DEPRECATED(5.8, "ElapsedTime is deprecated, it is no longer in use.")
	float ElapsedTime = 0.f;

	/** Initializes this instance's parameters to the template's */
	void InitializeParameters(const FInstancedPropertyBag& InTemplateParameters);

	/** Gets the execution status of the state instance */
	UE_API UE::SceneState::EExecutionStatus GetStatus() const;

	/** Sets the execution status of the state instance */
	void SetStatus(UE::SceneState::EExecutionStatus InStatus);

	/** Current status of this state instance */
	UE_DEPRECATED(5.8, "Public access to Status is deprecated, and it will become private in a future release. Please update code to use the setter/getter instead.")
	UE::SceneState::EExecutionStatus Status = UE::SceneState::EExecutionStatus::NotStarted;

	/** Get an identifier for this instance */
	UE_INTERNAL UE_API uint16 GetInstanceId() const;

	FStructView GetParametersMutableView()
	{
		return Parameters.GetMutableValue();
	}

private:
	/** Instanced state parameters */
	UPROPERTY()
	FInstancedPropertyBag Parameters;

	/** The id for this instance. This is used to differentiate state instances for a same state and consequently task instances for a same task*/
	uint16 InstanceId;
};

#undef UE_API
