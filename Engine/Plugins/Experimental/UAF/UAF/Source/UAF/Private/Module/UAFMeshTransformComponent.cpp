// Copyright Epic Games, Inc. All Rights Reserved.

#include "Module/UAFMeshTransformComponent.h"

#include "Module/AnimNextModuleInstance.h"
#include "RigVMCore/RigVMWorldTransformDataSource.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(UAFMeshTransformComponent)

void FUAFMeshTransformComponent::SetMeshTransform(const FTransform& InMeshTransform)
{
	MeshTransform = InMeshTransform;
	bHasMeshTransform = true;
	if (WorldTransformDataSource)
	{
		WorldTransformDataSource->SetWorldTransform(MeshTransform);
	}
}

URigVMWorldTransformDataSource* FUAFMeshTransformComponent::GetWorldTransformDataSource()
{
	if (WorldTransformDataSource == nullptr)
	{
		UObject* HostObject = GetModuleInstance().GetObject();
		UObject* Outer = HostObject ? HostObject : (UObject*)GetTransientPackage();
		WorldTransformDataSource = NewObject<URigVMWorldTransformDataSource>(Outer);
		WorldTransformDataSource->SetWorldTransform(MeshTransform);
	}
	return WorldTransformDataSource;
}
