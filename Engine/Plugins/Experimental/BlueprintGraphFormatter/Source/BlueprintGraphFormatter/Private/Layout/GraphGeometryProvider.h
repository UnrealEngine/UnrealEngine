// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Math/Vector2D.h"

class UEdGraphNode;
class UEdGraphNode_Comment;
class UEdGraphPin;

/**
 * Supplies the measurements copied node text does not carry: node size and pin positions.
 * The editor implementation reads Slate widgets; tests use a deterministic fake.
 */
class IGraphGeometryProvider
{
public:
	virtual ~IGraphGeometryProvider() = default;

	/** Returns false when no measurement is available and the heuristic should be used. */
	virtual bool GetNodeSize(const UEdGraphNode* Node, FVector2f& OutSize) = 0;

	/** Pin center relative to the node's top-left corner. Returns false when unknown. */
	virtual bool GetPinOffset(const UEdGraphPin* Pin, FVector2f& OutOffset) = 0;

	/** Height of the comment title bar. Returns false when unknown. */
	virtual bool GetCommentTitleBarHeight(const UEdGraphNode_Comment* Comment, float& OutHeight) = 0;

	/**
	 * A function giving the title bar height the comment would have at a given box width. The title wraps at the
	 * box width, so the height measured now only describes today's width. Holds copies only, never a pointer into
	 * the editor. Returns an unbound function when unknown.
	 */
	virtual TFunction<float(float)> MakeCommentTitleHeightFunction(const UEdGraphNode_Comment* Comment, float MeasuredHeight) { return nullptr; }

	/** Height of the node's comment bubble, which hangs above the node. Returns false when unknown. */
	virtual bool GetNodeBubbleHeight(const UEdGraphNode* Node, float& OutHeight) { return false; }

	/**
	 * Height the comment box's pinned bubble has, or would have once shown. Computed from the text alone so a press
	 * that turns the bubble on measures the same as the next one. Returns false when unknown.
	 */
	virtual bool GetCommentBubbleHeight(const UEdGraphNode_Comment* Comment, float& OutHeight) { return false; }

	/**
	 * Size of a reroute node widget and the pin center inside it, as last measured on any reroute. Returns false when
	 * no reroute has been measured yet and the estimate must stand in.
	 */
	virtual bool GetKnotGeometry(FVector2f& OutSize, FVector2f& OutPinOffset) { return false; }
};

/**
 * Coarse geometry used when no widget exists. Numbers approximate a default-zoom
 * Blueprint node: a title bar plus one row per pin.
 */
struct FHeuristicGeometry
{
	static constexpr float TitleHeight = 32.f;
	static constexpr float PinRowHeight = 24.f;
	static constexpr float MinNodeWidth = 160.f;
	static constexpr float CharWidth = 8.f;
	static constexpr float CompactNodeHeight = 32.f;
	static inline const FVector2f KnotSize = FVector2f(42.f, 24.f);
	static constexpr float CommentTitleBarHeight = 32.f;

	static FVector2f NodeSize(bool bHasTitle, int32 NumInputs, int32 NumOutputs, int32 TitleLength)
	{
		if (!bHasTitle)
		{
			return FVector2f(MinNodeWidth, CompactNodeHeight);
		}
		const float Width = FMath::Max(MinNodeWidth, CharWidth * TitleLength + 32.f);
		const float Height = TitleHeight + PinRowHeight * FMath::Max(1, FMath::Max(NumInputs, NumOutputs));
		return FVector2f(Width, Height);
	}

	/** A node's comment bubble: wrapped text lines plus padding and the tail that points at the node. */
	static float NodeBubbleHeight(int32 TextLength, float NodeWidth)
	{
		const float CharsPerLine = FMath::Max(8.f, FMath::Max(NodeWidth, MinNodeWidth) / 7.f);
		const int32 Lines = FMath::Max(1, FMath::CeilToInt(TextLength / CharsPerLine));
		return 28.f + 18.f * Lines;
	}

	/**
	 * A stand-in used only when no widget can be built for the node, which the format log reports. A compact node's
	 * pins all sit on its center row here; the layout is approximate for such a node until it can be measured.
	 */
	static FVector2f PinOffset(bool bHasTitle, bool bOutput, int32 OrderInDirection, const FVector2f& NodeSize)
	{
		const float X = bOutput ? NodeSize.X : 0.f;
		const float Y = bHasTitle
			? TitleHeight + PinRowHeight * OrderInDirection + PinRowHeight * 0.5f
			: NodeSize.Y * 0.5f;
		return FVector2f(X, Y);
	}

	static FVector2f KnotPinOffset(bool bOutput)
	{
		return KnotSize * 0.5f;
	}
};
