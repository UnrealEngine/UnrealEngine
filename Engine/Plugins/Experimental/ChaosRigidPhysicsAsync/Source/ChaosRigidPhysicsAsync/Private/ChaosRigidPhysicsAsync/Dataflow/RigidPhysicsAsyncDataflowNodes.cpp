// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosRigidPhysicsAsync/Dataflow/RigidPhysicsAsyncDataflowNodes.h"
#include "Dataflow/Interfaces/DataflowPhysicsSolver.h"
#include "Dataflow/DataflowSimulationNodes.h"
#include "Dataflow/DataflowSimulationManager.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "Dataflow/DataflowNodeColorsRegistry.h"
#include "ChaosRigidPhysicsAsync/RigidFactoryAsync.h"
#include "ChaosRigidPhysicsAsync/RigidBodyAsync.h"
#include "ChaosRigidPhysicsAsync/RigidSceneSettingsAsync.h"
#include "RigidPhysics/RigidBody.h"
#include "RigidPhysics/RigidContext.h"
#include "RigidPhysics/RigidModifier.h"
#include "RigidPhysics/RigidScene.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigidPhysicsAsyncDataflowNodes)
void RegisterRigidPhysicsAsyncDataflowSimulationNodes()
{
#if UE_RIGIDPHYSICS_API_ENABLED
	DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FRigidSceneSetupDataflowNode);
#endif
}

void FRigidSceneSetupDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Output) const
{
#if UE_RIGIDPHYSICS_API_ENABLED
	using namespace Chaos;
	using namespace Chaos::Rigids::Async;
	using namespace UE::Physics;

	if(Context.IsA(UE::Dataflow::FDataflowSimulationContext::StaticType()))
	{
		UE::Dataflow::FDataflowSimulationContext& SimulationContext = StaticCast<UE::Dataflow::FDataflowSimulationContext&>(Context);
		if (Output->IsA(&State))
		{
			FRigidPhysicsSceneDataflowState InState;
			InState.Factory = MakeShareable(new FRigidFactoryAsync);
			FRigidSceneSettingsAsync SceneSettings;
			InState.Handle = InState.Factory->CreateScene(FRigidDebugName(SimulationContext.GetRigidSceneName()), &SceneSettings);
			SetValue(SimulationContext, InState, &State);
		}
	}
#endif
}