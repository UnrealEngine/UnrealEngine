// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "ChaosMoverStateMachine.h"
#include "MoveLibrary/MovementMixer.h"
#include "MoveLibrary/MoverBlackboard.h"

namespace Chaos
{
	class FCollisionContactModifier;
}

namespace UE::ChaosMover
{
	class CHAOSMOVER_API FSimulation
	{
	public:
		FSimulation() = default;
		FSimulation(const FSimulation&) = delete;
		const FSimulation& operator=(const FSimulation&) = delete;
		virtual ~FSimulation();

		void Init(const FMoverSyncState& InitialSyncState);
		void SimulationTick(const FMoverTimeStep& TimeStep, const FSimulationInputData& InputData, FSimulationOutputData& OutputData);
		void ModifyContacts(Chaos::FCollisionContactModifier& Modifier);

		void InitNetInputData(const FMoverInputCmdContext& InNetInputCmd);
		void ApplyNetInputData(const FMoverInputCmdContext& InNetInputCmd);
		void BuildNetInputData(FMoverInputCmdContext& OutNetInputCmd) const;
		void ApplyNetStateData(const FMoverSyncState& InNetSyncState);
		void BuildNetStateData(FMoverSyncState& OutNetSyncState) const;

	protected:
		virtual void OnInit();
		virtual void OnPreSimulationTick(const FMoverTimeStep& TimeStep, const FSimulationInputData& InputData);
		virtual void OnSimulationTick(const FMoverTimeStep& TimeStep, const FSimulationInputData& InputData, FSimulationOutputData& OutputData);
		virtual void OnPostSimulationTick(const FMoverTimeStep& TimeStep, const FSimulationOutputData& OutputData);
		virtual void OnModifyContacts(Chaos::FCollisionContactModifier& Modifier);

		FMoverSyncState SyncState;

	public:
		FMoverStateMachine MoverStateMachine;
		TWeakObjectPtr<UMoverBlackboard> SimBlackboardWeakPtr;
		TWeakObjectPtr<UMovementMixer> MovementMixerWeakPtr;

	private:
		FMoverInputCmdContext InputCmd;
		bool bInputCmdOverridden = false;
	};

} // namespace UE::ChaosMover