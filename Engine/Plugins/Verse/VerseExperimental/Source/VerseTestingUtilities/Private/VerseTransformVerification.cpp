// Copyright Epic Games, Inc. All Rights Reserved.

#include "UObject/ObjectPtr.h"
#include "Misc/Optional.h"

#include "GameFramework/PlayerController.h"

#include "Engine/World.h"

#include "Entity.h"
#include "SpatialMath/Transform.h"
#include "Agent/VerseAgent.h"

#include "TransformVerificationComponent.h"
#include "TransformEntityComponent.h"

#include "Entity.gen.h"
#include "VerseTestingUtilities.gen.ipp"

namespace verse::SceneGraph
{
	FVerseResult WaitForTransform_Internal(
		TVerseCall<bool> Call,
		TNonNullPtr<verse::entity> Entity,
		TNonNullPtr<verse::agent> Agent,
		FVTransform const& NewExpectedTransform,
		bool bIsLocalTransform,
		double Timeout)
	{
		FExecutionContext Context = FExecutionContext::GetActiveContext();

		UWorld* World = Agent->GetWorld();
		if (!IsValid(World))
		{
			UE_LOGF(LogVerseTransformVerification, Error, "Cannot wait for transform to be replicated on client when no World was found.");
			return Call.Return(Context, false);
		}

		APlayerController* PlayerController = Cast<APlayerController>(Agent->GetController());
		if (!IsValid(PlayerController))
		{
			UE_LOGF(LogVerseTransformVerification, Error, "Cannot wait for transform to be replicated on client as no PlayerController was found.");
			return Call.Return(Context, false);
		}

		if (!ensure(PlayerController->HasAuthority()))
		{
			UE_LOGF(LogVerseTransformVerification, Error, "PlayerController doesn't have authority. Can't start transform verification on the client side.");
			return Call.Return(Context, false);
		}

		UTransformVerificationComponent* TransformVerificationComponent = PlayerController->FindComponentByClass<UTransformVerificationComponent>();
		if (!IsValid(TransformVerificationComponent))
		{
			TransformVerificationComponent = NewObject<UTransformVerificationComponent>(PlayerController);
			if (TransformVerificationComponent)
			{
				TransformVerificationComponent->RegisterComponent();
			}
		}

		if (!IsValid(TransformVerificationComponent))
		{
			UE_LOGF(LogVerseTransformVerification, Error, "Unable to create a UTransformVerificationComponent.");
			return Call.Return(Context, false);
		}

		const float ServerTimeout = Timeout + 1.0f;
		TransformVerificationComponent->VerifyTransform(Call, Entity, VerseSpatialMath::GetFTransform(NewExpectedTransform), bIsLocalTransform, Timeout, ServerTimeout);

		return Call.Suspend(Context);
	}

	FVerseResult operator_U_2eWaitForGlobalTransform_U(
		TVerseCall<bool> Call,
		TNonNullPtr<verse::entity> Entity,
		TNonNullPtr<verse::agent> Agent,
		FVTransform const& NewGlobalTransform,
		double Timeout)
	{
		constexpr bool bIsLocalTransform = false;
		return WaitForTransform_Internal(Call, Entity, Agent, NewGlobalTransform, bIsLocalTransform, Timeout);	
	}

	FVerseResult operator_U_2eWaitForLocalTransform_U(
		TVerseCall<bool> Call,
		TNonNullPtr<verse::entity> Entity,
		TNonNullPtr<verse::agent> Agent,
		FVTransform const& NewLocalTransform,
		double Timeout)
	{
		constexpr bool bIsLocalTransform = true;
		return WaitForTransform_Internal(Call, Entity, Agent, NewLocalTransform, bIsLocalTransform, Timeout);
	}
}
