// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimNextExports.h"
#include "RigVMModel/RigVMGraph.h"

FAnimNextManifestNodeData::FAnimNextManifestNodeData(const TObjectPtr<URigVMGraph>& InModelGraph, const FString& InNodeName, const FString& InNodeCategory, const FString& InMenuDesc, const FString& InToolTip)
	: ModelGraph(FSoftObjectPath::ConstructFromObject(InModelGraph))
	, NodeName(InNodeName)
	, NodeCategory(InNodeCategory)
	, MenuDesc(InMenuDesc)
	, ToolTip(InToolTip)
{}
