// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ConnectionDrawingPolicy.h"

class UStateTreeState;
class UUAFSandboxStateTreeUXGraph;

namespace UE::UAF::StateTreeUX
{
	/**
	 * Draws the State Graph's wires between cards rather than pins, from the geometry the graph worked out when it was
	 * built (StateTreeUXWireRouter for the routes, StateTreeUXWireGeometry for what goes along them): each wire broken
	 * where another crosses it, a filled arrowhead along its last leg, numbered priority pips where transitions share a
	 * wire, and with arrows on, chevrons pointing the way it runs. When a state is selected, wires that do not touch it
	 * or its children fade back.
	 */
	class FStateTreeUXConnectionDrawingPolicy : public FConnectionDrawingPolicy
	{
	public:
		FStateTreeUXConnectionDrawingPolicy(int32 InBackLayerID, int32 InFrontLayerID, float InZoomFactor, const FSlateRect& InClippingRect, FSlateWindowElementList& InDrawElements, UUAFSandboxStateTreeUXGraph* InGraph);

		//~ FConnectionDrawingPolicy
		virtual void Draw(TMap<TSharedRef<SWidget>, FArrangedWidget>& InPinGeometries, FArrangedChildren& ArrangedNodes) override;
		virtual void DetermineWiringStyle(UEdGraphPin* OutputPin, UEdGraphPin* InputPin, FConnectionParams& Params) override;
		virtual void DrawPreviewConnector(const FGeometry& PinGeometry, const FVector2f& StartPoint, const FVector2f& EndPoint, UEdGraphPin* Pin) override;
		virtual void DrawConnection(int32 LayerId, const FVector2f& Start, const FVector2f& End, const FConnectionParams& Params) override;

	private:
		FVector2f ToScreen(const FVector2D& GraphPoint) const;
		void DrawLine(TConstArrayView<FVector2D> GraphPoints, const FLinearColor& Color, int32 LayerId, float Thickness = 1.5f);
		void DrawArrowhead(TConstArrayView<FVector2D> Points, const FLinearColor& Color, double Scale = 1.0);
		void DrawPips(TConstArrayView<FVector2D> Centres, const TArray<int32>& PriorityNumbers, const FLinearColor& Color, int32 EmphasisedPip = INDEX_NONE, const FLinearColor& EmphasisColor = FLinearColor::White);
		bool IsRelatedToSelection(const UStateTreeState* Source, const UStateTreeState* Target) const;

		UUAFSandboxStateTreeUXGraph* Graph = nullptr;
		TArray<const UStateTreeState*> SelectedStates;

		/** The transition selected in any view, which draws its wire selected and mutes the rest. */
		FGuid SelectedTransition;

		/** While a new transition is dragged: whether the pointer is over a card it could end on. Until then the preview is dashed. */
		bool bPreviewValid = false;
		FVector2f ScreenOrigin = FVector2f::ZeroVector;
	};
}
