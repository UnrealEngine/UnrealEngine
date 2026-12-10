// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowToolNode.h"
#include "Dataflow/StrokeField/DataflowStrokeViews.h"
#include "UObject/ObjectPtr.h"

#include "DataflowStrokeViewNode.generated.h"

#define UE_API DATAFLOWSTROKEFIELD_API

class UDataflowMesh;

/**
* One drawing, made with the stroke tool over the construction viewport.
*
* A node contributes exactly one view, that is one drawing session from one frozen camera.
* Chaining nodes over the Views pin accumulates them, and a StrokeFieldSampler downstream turns the accumulated set into direction, weight and arc length.
* Authoring is kept apart from sampling so a chain of drawings has one place that decides how they are blended, rather than one per node.
*
* The drawing itself lives in the tool node's snapshots rather than on the node, so the artist can keep several attempts and pick between them from the snapshot panel.
* Whichever is active is the one this node contributes.
*/
USTRUCT(meta = (Experimental, Icon = "Icons.Edit"))
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeViewNode is experimental.") FDataflowStrokeViewNode : public FDataflowToolNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowStrokeViewNode, "StrokeView", "StrokeField", "Doodle Draw Paint Stroke Tool")

public:
	FDataflowStrokeViewNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

	/** Store a drawing as a new snapshot and make it the active one. The tool calls this on accept. */
	UE_API void SaveView(UE::Dataflow::FContext& Context, const FDataflowStrokeView& InView);

	/** Read the active snapshot back as a view, under the node's current settings. False when there is no snapshot. */
	UE_API bool LoadView(const UE::Dataflow::FContext& Context, FDataflowStrokeView& OutView) const;

private:
	/** Views drawn upstream. This node appends its own, so a chain carries every drawing. */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Views"))
	FDataflowStrokeViews Views;

	/** Surface the artist draws against. */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Surface"))
	TObjectPtr<UDataflowMesh> Surface;

	/** Applied to whichever snapshot is active, so they can still be tuned once the drawing is made. */
	UPROPERTY(EditAnywhere, Category = "Stroke View")
	FDataflowStrokeViewSettings Settings;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

namespace UE::Dataflow
{
	void RegisterStrokeFieldNodes();
}

#undef UE_API
