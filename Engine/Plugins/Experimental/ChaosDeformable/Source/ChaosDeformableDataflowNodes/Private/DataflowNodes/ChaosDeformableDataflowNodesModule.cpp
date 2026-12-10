// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/DeformableAsset.h"
#include "Dataflow/DataflowAnyTypeRegistry.h"
#include "Dataflow/DataflowCategoryRegistry.h"
#include "Dataflow/DataflowNodeColorsRegistry.h"
#include "Dataflow/DataflowNodeFactory.h"
#include "DataflowNodes/DeformableAssetAnyType.h"
#include "DataflowNodes/DeformableAssetTerminalNode.h"
#include "DataflowNodes/ChaosDeformableBakeInverseMuscleActivationNode.h"
#include "DataflowNodes/ChaosDeformableCreateSpringConstraintNode.h"
#include "DataflowNodes/ChaosDeformableGeometryCacheGenerationNode.h"
#include "DataflowNodes/ChaosDeformableInverseMuscleActivationJointsNode.h"
#include "DataflowNodes/ChaosDeformableSimulationAssetCollisionConfigNode.h"
#include "DataflowNodes/ChaosDeformableSimulationFleshConfigNode.h"
#include "DataflowNodes/ChaosDeformableSimulationSolverConfigNode.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

namespace UE::Chaos::Deformable
{
	namespace Private
	{
		static const FLinearColor ChaosDeformableAssetNodeHeaderColor = FColor(139, 255, 66);
		static const FLinearColor ChaosDeformableAssetNodeBodyColor = FColor(139, 255, 66, 127);
		static void RegisterDataflowNodes()
		{
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY_NODE_COLORS_BY_CATEGORY("Deformable", ChaosDeformableAssetNodeHeaderColor, ChaosDeformableAssetNodeBodyColor);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FDeformableAssetTerminalNode);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosDeformableBakeInverseMuscleActivationNode);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosDeformableCreateSpringConstraintNode);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosDeformableGeometryCacheGenerationNode);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosDeformableInverseMuscleActivationJointsNode);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosDeformableSimulationAssetCollisionConfigNode);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosDeformableSimulationFleshConfigNode);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FChaosDeformableSimulationSolverConfigNode);
		}

		static void RegisterAnyTypes()
		{
			constexpr float DefaultWireThickness = 1.5f;
			UE_DATAFLOW_REGISTER_ANYTYPE(FDeformableSupportedAssetOrArrayAnyType);
			DATAFLOW_NODE_REGISTER_CREATION_FACTORY_PIN_SETTINGS_BY_TYPE("FDeformableSupportedAssetOrArrayAnyType", ChaosDeformableAssetNodeHeaderColor, DefaultWireThickness);
		}
	}  // End namespace Private

	class FChaosDeformableDataflowNodesModule : public IModuleInterface
	{
	public:
		virtual void StartupModule() override
		{
			Private::RegisterAnyTypes();
			Private::RegisterDataflowNodes();
			UE_DATAFLOW_REGISTER_CATEGORY_FORASSET_TYPE("Flesh", UDeformableAsset);
			UE_DATAFLOW_REGISTER_CATEGORY_FORASSET_TYPE("Cloth", UDeformableAsset);
			UE_DATAFLOW_REGISTER_CATEGORY_FORASSET_TYPE("GeometryCollection", UDeformableAsset);

			// The cloth collection view modes and rendering callbacks are registered by the ChaosClothAssetDataflowNodes module
		}

		virtual void ShutdownModule() override
		{
		}
	};
}  // End namespace UE::Chaos::Deformable

IMPLEMENT_MODULE(UE::Chaos::Deformable::FChaosDeformableDataflowNodesModule, ChaosDeformableDataflowNodes)
