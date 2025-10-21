// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/ChaosMoverConsoleVariables.h"

#include "HAL/IConsoleManager.h"

#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "ChaosMover/ChaosMoverSimulation.h"
#include "MoverComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"

namespace UE::ChaosMover
{
	namespace CVars
	{
		bool bForceSingleThreadedGT = true;
		FAutoConsoleVariableRef CVarChaosMoverForceSingleThreadedGT(TEXT("ChaosMover.ForceSingleThreadedGT"),
			bForceSingleThreadedGT, TEXT("Force updates on the game thread to be single threaded."));

		bool bForceSingleThreadedPT = true;
		FAutoConsoleVariableRef CVarChaosMoverForceSingleThreadedPT(TEXT("ChaosMover.ForceSingleThreadedPT"),
			bForceSingleThreadedPT, TEXT("Force updates on the physics thread to be single threaded."));

		bool bDrawGroundQueries = false;
		FAutoConsoleVariableRef CVarChaosMoverDrawGroundQueries(TEXT("ChaosMover.DebugDraw.GroundQueries"),
			bDrawGroundQueries, TEXT("Draw ground queries."));

		bool bDrawOverlapQueries = false;
		FAutoConsoleVariableRef CVarChaosMoverDrawOverlapQueries(TEXT("ChaosMover.DebugDraw.OverlapQueries"),
			bDrawOverlapQueries, TEXT("Draw overlap queries."));

		bool bSkipGenerateMoveIfOverridden = true;
		FAutoConsoleVariableRef CVarChaosMoverSkipGenerateMoveIfOverridden(TEXT("ChaosMover.Perf.SkipGenerateMoveIfOverridden"),
			bSkipGenerateMoveIfOverridden, TEXT("If true and we have a layered move fully overriding movement, then we will skip calling OnGenerateMove on the active movement mode for better performance\n"));

		int32 InstantMovementEffectIDHistorySize = 30;
		FAutoConsoleVariableRef CVarChaosMoverInstantMovementEffectIDHistorySize(TEXT("ChaosMover.Networking.InstantMovementEffectIDHistorySize"),
			InstantMovementEffectIDHistorySize, TEXT("Number of past frames for which we keep the last seen instant movement effect IDs, to avoid duplicate processing of events when input is repeated\n"));

		static FAutoConsoleCommandWithWorld TeleportOnlyClientCommand
		(
			TEXT("ChaosMover.Debug.TeleportClientOnly"),
			TEXT("Sends an instant movement effect to teleport the locally controlled character if it has a UMoverComponent"),
			FConsoleCommandWithWorldDelegate::CreateStatic([](UWorld* World)
				{
					APlayerController* LocalPlayerController = World ? World->GetFirstPlayerController() : nullptr;
					APawn* LocalPawn = LocalPlayerController ? LocalPlayerController->GetPawn().Get() : nullptr;
					UMoverComponent* MoverComponent = LocalPawn ? LocalPawn->FindComponentByClass<UMoverComponent>() : nullptr;
					if (!MoverComponent)
					{
						return;
					}

					auto TeleportLambda = [](FApplyMovementEffectParams_Async& ApplyEffectParams, FMoverSyncState& OutputState)->bool
					{
						if (UChaosMoverSimulation* ChaosMoverSimulation = Cast<UChaosMoverSimulation>(ApplyEffectParams.Simulation))
						{
							if (const FMoverDefaultSyncState* DefaultSyncState = OutputState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>())
							{
								static FVector TeleportDeltaLocation(0, 0, 500);
								FVector TargetLocation = DefaultSyncState->GetLocation_WorldSpace() + TeleportDeltaLocation;
								ChaosMoverSimulation->AttemptTeleport(*ApplyEffectParams.TimeStep, FTransform(DefaultSyncState->GetOrientation_WorldSpace(), TargetLocation), /* bUseActorRotation = */ true, OutputState);
								return true;
							}
						}
						return false;
					};

					TSharedPtr<FAsyncLocalOnlyInstantMovementEffect> EffectPtr = MakeShared<FAsyncLocalOnlyInstantMovementEffect>();
					static FName EffectName("TeleportOnlyInstantMovementEffect");
					EffectPtr->OptionalName = EffectName;
					EffectPtr->AsyncFunction = TeleportLambda;
					MoverComponent->QueueInstantMovementEffect(EffectPtr);
				}));
	}
}