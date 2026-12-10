// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UObject/ObjectPtr.h"
#include "Misc/Optional.h"

#include "GameFramework/PlayerController.h"

#include "Engine/World.h"

#include "Entity.h"
#include "SpatialMath/Rotation.h"
#include "SpatialMath/Transform.h"
#include "SpatialMath/Vector3.h"

#include "Agent/VerseAgent.h"

#include "TransformVerificationComponent.h"
#include "TransformEntityComponent.h"

#include "TeleportVerificationComponent.h"

#include "VerseTestingUtilitiesLog.h"

#include "VerseTestingUtilities.gen.ipp"

namespace verse::SceneGraph
{
	constexpr float MinimumServerVerificationTimeout = 2.0f;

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
			UE_LOGF(LogVerseTestingUtilities, Error, "Cannot wait for transform to be replicated on client when no World was found.");
			return Call.Return(Context, false);
		}

		APlayerController* PlayerController = Cast<APlayerController>(Agent->GetController());
		if (!IsValid(PlayerController))
		{
			UE_LOGF(LogVerseTestingUtilities, Error, "Cannot wait for transform to be replicated on client as no PlayerController was found.");
			return Call.Return(Context, false);
		}

		if (!ensure(PlayerController->HasAuthority()))
		{
			UE_LOGF(LogVerseTestingUtilities, Error, "PlayerController doesn't have authority. Can't start transform verification on the client side.");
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
			UE_LOGF(LogVerseTestingUtilities, Error, "Unable to create a UTransformVerificationComponent.");
			return Call.Return(Context, false);
		}

		const float ServerTimeout = FMath::Max(Timeout + 1.0f, MinimumServerVerificationTimeout);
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

	FVerseResult operator_U_2eWaitForTeleportTo_U(
		TVerseCall<bool> Call,
		TNonNullPtr<verse::agent> Agent,
		FVVector3 const& ExpectedPosition,
		FVRotation const& ExpectedRotation,
		double PositionTolerance,
		double RotationToleranceDegrees,
		bool bIgnoreUp,
		double VelocityTolerance,
		double Timeout)
	{
		FExecutionContext Context = FExecutionContext::GetActiveContext();

		UWorld* World = Agent->GetWorld();
		if (!IsValid(World))
		{
			UE_LOGF(LogVerseTestingUtilities, Error, "Cannot wait for teleport to be replicated on client when no World was found.");
			return Call.Return(Context, false);
		}

		APlayerController* PlayerController = Cast<APlayerController>(Agent->GetController());
		if (!IsValid(PlayerController))
		{
			UE_LOGF(LogVerseTestingUtilities, Error, "Cannot wait for teleport to be replicated on client as no PlayerController was found.");
			return Call.Return(Context, false);
		}

		if (!ensure(PlayerController->HasAuthority()))
		{
			UE_LOGF(LogVerseTestingUtilities, Error, "PlayerController doesn't have authority. Can't start teleport verification on the client side.");
			return Call.Return(Context, false);
		}

		UTeleportVerificationComponent* TeleportVerificationComponent = PlayerController->FindComponentByClass<UTeleportVerificationComponent>();
		if (!IsValid(TeleportVerificationComponent))
		{
			TeleportVerificationComponent = NewObject<UTeleportVerificationComponent>(PlayerController);
			if (TeleportVerificationComponent)
			{
				TeleportVerificationComponent->RegisterComponent();
			}
		}

		if (!IsValid(TeleportVerificationComponent))
		{
			UE_LOGF(LogVerseTestingUtilities, Error, "Unable to create a UTeleportVerificationComponent.");
			return Call.Return(Context, false);
		}

		const float ServerTimeout = FMath::Max(Timeout + 1.0f, MinimumServerVerificationTimeout);
		TeleportVerificationComponent->VerifyTeleport(
			Call,
			VerseSpatialMath::ToFVector(ExpectedPosition),
			ExpectedRotation.Quaternion,
			PositionTolerance,
			RotationToleranceDegrees,
			bIgnoreUp,
			VelocityTolerance,
			Timeout, ServerTimeout);

		return Call.Suspend(Context);
	}
}