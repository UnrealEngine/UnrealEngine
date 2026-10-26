// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextExports.h"
#include "RigVMModel/RigVMGraph.h"

FAnimNextManifestNodeData::FAnimNextManifestNodeData(const TObjectPtr<URigVMGraph>& InModelGraph, const FString& InNodeName, const FString& InNodeCategory, const FString& InMenuDesc, const FString& InToolTip)
	: ModelGraph(FSoftObjectPath::ConstructFromObject(InModelGraph))
	, NodeName(InNodeName)
	, NodeCategory(InNodeCategory)
	, MenuDesc(InMenuDesc)
	, ToolTip(InToolTip)
{}
