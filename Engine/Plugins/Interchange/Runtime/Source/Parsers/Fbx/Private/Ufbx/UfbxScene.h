// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UInterchangeBaseNodeContainer;
class UInterchangeSceneNode;

struct ufbx_node;typedef ufbx_node ufbx_node;

namespace UE::Interchange::Private
{
	class FUfbxParser;

	class FUfbxScene
	{
	public:
		explicit FUfbxScene(FUfbxParser& InParser)
			: Parser(InParser)
		{}

		void InitHierarchy(UInterchangeBaseNodeContainer& NodeContainer);
		void ProcessNodes(UInterchangeBaseNodeContainer& NodeContainer);
		void AddAnimation(UInterchangeBaseNodeContainer& NodeContainer);

	private:
		void ProcessNode(UInterchangeBaseNodeContainer& NodeContainer, const ufbx_node& Node);

		FUfbxParser& Parser;

		TSet<uint32> CommonJointRootNodes;
	};

}
