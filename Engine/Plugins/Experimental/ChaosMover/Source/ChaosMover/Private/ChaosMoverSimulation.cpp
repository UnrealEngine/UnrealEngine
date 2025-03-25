// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosMover/ChaosMoverSimulation.h"

#include "ChaosMover/ChaosMoverLog.h"
#include "ChaosMover/ChaosMoverSimulationTypes.h"
#include "MoverSimulationTypes.h"
#include "Framework/Threading.h"
#include "PBDRigidsSolver.h"
#include "MovementModeStateMachine.h"
#include "MoveLibrary/MovementMixer.h"
#include "MoveLibrary/MoverBlackboard.h"
#include "UObject/UObjectGlobals.h"
#include "MoverDeveloperSettings.h"

namespace UE::ChaosMover
{
	FSimulation::~FSimulation()
	{
	}
	
	void FSimulation::InitNetInputData(const FMoverInputCmdContext& InNetInputCmd)
	{
		InputCmd = InNetInputCmd;
	}

	void FSimulation::ApplyNetInputData(const FMoverInputCmdContext& InNetInputCmd)
	{
		InputCmd = InNetInputCmd;
		bInputCmdOverridden = true;
	}

	void FSimulation::BuildNetInputData(FMoverInputCmdContext& OutNetInputCmd) const
	{
		OutNetInputCmd = InputCmd;
	}

	void FSimulation::ApplyNetStateData(const FMoverSyncState& InNetSyncState)
	{
		SyncState = InNetSyncState;
	}

	void FSimulation::BuildNetStateData(FMoverSyncState& OutNetSyncState) const
	{
		OutNetSyncState = SyncState;
	}

	void FSimulation::Init(const FMoverSyncState& InitialSyncState)
	{
		SyncState = InitialSyncState;
		OnInit();
	}

	void FSimulation::OnInit()
	{
		
	}

	void FSimulation::SimulationTick(const FMoverTimeStep& TimeStep, const FSimulationInputData& InputData, FSimulationOutputData& OutputData)
	{
		Chaos::EnsureIsInPhysicsThreadContext();

		OnPreSimulationTick(TimeStep, InputData);
		OnSimulationTick(TimeStep, InputData, OutputData);
		OnPostSimulationTick(TimeStep, OutputData);
	}

	void FSimulation::ModifyContacts(Chaos::FCollisionContactModifier& Modifier)
	{
		Chaos::EnsureIsInPhysicsThreadContext();

		OnModifyContacts(Modifier);
	}

	void FSimulation::OnPreSimulationTick(const FMoverTimeStep& TimeStep, const FSimulationInputData& InputData)
	{
		if (bInputCmdOverridden)
		{
			InputData.InputCmd = InputCmd;
		}
	}

	void FSimulation::OnSimulationTick(const FMoverTimeStep& TimeStep, const FSimulationInputData& InputData, FSimulationOutputData& OutputData)
	{
		TStrongObjectPtr<UMoverBlackboard> SimBlackboard = SimBlackboardWeakPtr.Pin();
		TStrongObjectPtr<UMovementMixer> MovementMixer = MovementMixerWeakPtr.Pin();

		if (!SimBlackboard || !MovementMixer)
		{
			// Looks like the movement component got deleted, no point in running the simulation
			return;
		}

		// JK: I'm not sure this is the right thing to do, but we need a way to pass extra input data that exists in FSimulationInputData that is not InputCmd
		// but still may be used by the simulation. I chose to use AuxState to pass that data for now, but I may rearrange things so we have a better pipe to send it through
		// One the things we want to fix is that we shouldn't copy all that info around and write it once exactly where it is read from
		FMoverAuxStateContext AuxState;
		AuxState.AuxStateCollection = InputData.InputParams;
		FMoverTickStartData TickStartData(InputData.InputCmd, SyncState, AuxState);

		FMoverTickEndData TickEndData;
		TickEndData.SyncState = SyncState;
		MoverStateMachine.OnSimulationTick(TimeStep, TickStartData, SimBlackboard.Get(), MovementMixer.Get(), TickEndData);

		OutputData.SyncState = TickEndData.SyncState;
		OutputData.LastUsedInputCmd = InputData.InputCmd;
	}

	void FSimulation::OnPostSimulationTick(const FMoverTimeStep& TimeStep, const FSimulationOutputData& OutputData)
	{
	}

	void FSimulation::OnModifyContacts(Chaos::FCollisionContactModifier& Modifier)
	{
	}

} // namespace UE::ChaosMover