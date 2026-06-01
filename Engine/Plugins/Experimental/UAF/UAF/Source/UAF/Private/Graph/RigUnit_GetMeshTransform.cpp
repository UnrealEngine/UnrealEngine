// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigUnit_GetMeshTransform.h"

#include "Module/AnimNextModuleInstance.h"
#include "Module/UAFMeshTransformComponent.h"
#include "UAFLogging.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RigUnit_GetMeshTransform)

FRigUnit_GetMeshTransform_Execute()
{
	using namespace UE::UAF;
	const FUAFAssetContextData& AssetContextData = ExecuteContext.GetContextData<FUAFAssetContextData>();
	FUAFAssetInstance& AssetInstance = AssetContextData.GetInstance();
	if (AssetInstance.GetRootInstance() == nullptr)
	{
		UAF_RIGUNIT_LOG(Warning, TEXT("Could not get mesh transform - Root module instance is not valid."));
		return;
	}
	const FUAFMeshTransformComponent& MeshTransformComponent = AssetInstance.GetRootInstance()->GetOrAddComponent<FUAFMeshTransformComponent>();
	Transform = MeshTransformComponent.GetMeshTransform();
}
