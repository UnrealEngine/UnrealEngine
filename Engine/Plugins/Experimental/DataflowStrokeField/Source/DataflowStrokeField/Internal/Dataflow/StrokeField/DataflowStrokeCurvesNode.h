// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Dataflow/DataflowNode.h"
#include "Dataflow/DataflowToolNode.h"
#include "Dataflow/StrokeField/DataflowStrokeCurves.h"
#include "UObject/ObjectPtr.h"

#include "DataflowStrokeCurvesNode.generated.h"

#define UE_API DATAFLOWSTROKEFIELD_API

class UDataflowMesh;

/**
* One drawing, made with the stroke curve tool over the construction viewport.
*
* A node holds as many cameras as it takes to get round the model, and the curves drawn from them.
* Curves are kept on the surface in world space rather than as points in the view they were drawn in,
* which is what lets one be seen from every angle, carried onto a surface edited upstream of the node,
* and kept when the artist reframes rather than thrown away.
*
* Chaining nodes over the Curves pin still accumulates, so a drawing can be split across nodes where
* that suits the graph. A StrokeCurveSampler downstream turns the accumulated set into direction,
* weight and arc length.
*
* The drawing lives in the tool node's snapshots rather than on the node, so the artist can keep
* several attempts and pick between them from the snapshot panel.
*/
USTRUCT(meta = (Experimental, Icon = "Icons.Edit"))
struct UE_EXPERIMENTAL(6.0, "Dataflow StrokeCurvesNode is experimental.") FDataflowStrokeCurvesNode : public FDataflowToolNode
{
	GENERATED_USTRUCT_BODY()
	DATAFLOW_NODE_DEFINE_INTERNAL(FDataflowStrokeCurvesNode, "StrokeCurves", "StrokeField", "Doodle Draw Paint Stroke Curve Tool")

public:
	FDataflowStrokeCurvesNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid = FGuid::NewGuid());

	/** Store a drawing as a new snapshot and make it the active one. The tool calls this on accept. */
	UE_API void SaveCurves(UE::Dataflow::FContext& Context, const FDataflowStrokeCurves& InCurves);

	/** Read the active snapshot back. False when there is no snapshot. */
	UE_API bool LoadCurves(const UE::Dataflow::FContext& Context, FDataflowStrokeCurves& OutCurves) const;

	/**
	* The surface to draw against, pulled through the graph. Null when nothing is connected.
	* The tool needs it to turn a stroke into points on the mesh, which is why it is reachable from
	* outside an evaluation.
	*/
	UE_API const UDataflowMesh* GetSurface(UE::Dataflow::FContext& Context) const;

	const FDataflowStrokeCurvesSettings& GetSettings() const
	{
		return Settings;
	}

private:
	/** Curves drawn upstream. This node appends its own, so a chain carries every drawing. */
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Curves"))
	FDataflowStrokeCurves Curves;

	/**
	* Surface the artist draws against, and that the curves are carried onto as it changes.
	* Required: without it a stroke has nothing to land on.
	*/
	UPROPERTY(meta = (DataflowInput, DataflowOutput, DataflowPassthrough = "Surface"))
	TObjectPtr<UDataflowMesh> Surface;

	/** Applied to whichever snapshot is active, so they can still be tuned once the drawing is made. */
	UPROPERTY(EditAnywhere, Category = "Stroke Curves")
	FDataflowStrokeCurvesSettings Settings;

	virtual void Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const override;
};

namespace UE::Dataflow
{
	void RegisterStrokeCurveNodes();
}

#undef UE_API
