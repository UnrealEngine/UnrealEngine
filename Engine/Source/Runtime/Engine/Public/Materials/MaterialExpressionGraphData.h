// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Materials/MaterialExpression.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "MaterialExpressionGraphData.generated.h"

class UEdGraphNode;

#if WITH_EDITORONLY_DATA

/**
 * The material editor's graph node for a UMaterialExpression. It lives in Engine, next to UEdGraphNode, so the expression
 * class itself doesn't need the graph types.
 */
UPARTIAL(UMaterialExpression)
struct FMaterialExpressionGraphData
{
	GENERATED_BODY()

	/** The node that shows the expression in the material editor graph, or null when no graph is open. */
	UPROPERTY(transient)
	TObjectPtr<UEdGraphNode> GraphNode;
};

#endif // WITH_EDITORONLY_DATA
