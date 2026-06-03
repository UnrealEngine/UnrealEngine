// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Types/InterchangeLODMeshData.h"


class UInterchangeBaseNodeContainer;
class UInterchangeTransformNode;
class UInterchangeBoneNode;
class UInterchangeSceneNode;

namespace UE::Interchange
{
	struct FFbxSkeletonParseHelper;
}

namespace UE
{
	namespace Interchange
	{
		struct FFbxLODGroupParseHelper
		{
			TMap<int32, TArray<FInterchangeLODMeshData>> SubMeshesPerLodIndices;

			void ProcessLODGroup(UInterchangeBaseNodeContainer* NodeContainer, FFbxSkeletonParseHelper& SkeletonParseHelper, UInterchangeTransformNode* InstantiatingNode);
		};
	}//ns Interchange
}//ns UE
