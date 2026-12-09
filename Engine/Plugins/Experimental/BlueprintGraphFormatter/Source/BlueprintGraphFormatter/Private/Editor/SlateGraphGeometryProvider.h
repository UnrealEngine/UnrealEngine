// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/Geometry.h"
#include "Layout/GraphGeometryProvider.h"

class SGraphNode;
class SGraphPanel;
class SWidget;

/** Measures nodes and pins from off screen node widgets (the panel's own when it hides pins). One instance serves one format; it caches per node. */
class FSlateGraphGeometryProvider : public IGraphGeometryProvider
{
public:
	explicit FSlateGraphGeometryProvider(SGraphPanel* InPanel) : Panel(InPanel) {}

	virtual bool GetNodeSize(const UEdGraphNode* Node, FVector2f& OutSize) override;
	virtual bool GetPinOffset(const UEdGraphPin* Pin, FVector2f& OutOffset) override;
	virtual bool GetCommentTitleBarHeight(const UEdGraphNode_Comment* Comment, float& OutHeight) override;
	virtual TFunction<float(float)> MakeCommentTitleHeightFunction(const UEdGraphNode_Comment* Comment, float MeasuredHeight) override;
	virtual bool GetNodeBubbleHeight(const UEdGraphNode* Node, float& OutHeight) override;
	virtual bool GetCommentBubbleHeight(const UEdGraphNode_Comment* Comment, float& OutHeight) override;
	virtual bool GetKnotGeometry(FVector2f& OutSize, FVector2f& OutPinOffset) override;

private:
	/** A node widget after one fresh prepass, with the geometry of every descendant from one arrangement walk. */
	struct FMeasuredNode
	{
		TSharedPtr<SGraphNode> Widget;
		TMap<const SWidget*, FGeometry> Geometries;
	};

	/** True below the panel's low-detail zoom threshold, where the panel's widgets no longer describe the 1:1 layout. */
	bool IsZoomedOut() const;
	/** True when the panel hides pins, so its own widgets are the only ones that match what is drawn. */
	bool ShouldUsePanelWidgets() const;
	/** The node's measurements, taken on first request from an off screen widget; null when no widget could be built. */
	const FMeasuredNode* Measure(const UEdGraphNode* Node);
	/** Remembers the last reroute measured in this process, so a graph without one still plans with real numbers. */
	void RememberKnotGeometry(const UEdGraphNode* Node, const FMeasuredNode& Entry);

	SGraphPanel* Panel = nullptr;
	TMap<FGuid, FMeasuredNode> Measured;

	/** Reroute widget size and pin center, set once any reroute has been measured; shared by every format in the process. */
	static TOptional<TPair<FVector2f, FVector2f>> KnotGeometry;
};
