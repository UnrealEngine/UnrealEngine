// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NaniteAssemblyEditorLibrary.h"

#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"

FNaniteAssemblyData UNaniteAssemblyEditorLibrary::GetStaticMeshAssemblyData(const UStaticMesh* Mesh)
{
	if (Mesh == nullptr)
	{
		return FNaniteAssemblyData();
	}

	return Mesh->GetNaniteSettings().NaniteAssemblyData;
}

FNaniteAssemblyData UNaniteAssemblyEditorLibrary::GetSkeletalMeshAssemblyData(const USkeletalMesh* Mesh)
{
	if (Mesh == nullptr)
	{
		return FNaniteAssemblyData();
	}

	return Mesh->NaniteSettings.NaniteAssemblyData;
}

bool UNaniteAssemblyEditorLibrary::IsNaniteAssembly(const UObject* Mesh)
{
	if (const UStaticMesh* StaticMesh = Cast<UStaticMesh>(Mesh))
	{
		return StaticMesh->IsNaniteAssembly();
	}

	if (const USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(Mesh))
	{
		return SkeletalMesh->IsNaniteAssembly();
	}

	return false;
}

FTransform UNaniteAssemblyEditorLibrary::GetAssemblyNodeTransform(const FNaniteAssemblyData& AssemblyData, int32 NodeIndex)
{
	if (!AssemblyData.Nodes.IsValidIndex(NodeIndex))
	{
		return FTransform::Identity;
	}

	return FTransform(AssemblyData.Nodes[NodeIndex].Transform);
}
