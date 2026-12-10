// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Debug/DebugDrawComponent.h"
#include "DebugRenderSceneProxy.h"
#include "Math/BoxSphereBounds.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "Math/Vector.h"
#include "Misc/Optional.h"
#include "Templates/Tuple.h"
#include "UObject/ObjectMacros.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "NavDrivablePathTestRenderingComponent.generated.h"

class APlayerController;
class UCanvas;
class UPrimitiveComponent;

#if UE_ENABLE_DEBUG_DRAWING
namespace UE::NavDrivablePath::Private
{
	/** Holds the text of the plan card drawn beside a testing actor: a result line, then label and value rows. */
	struct FPlanCard
	{
		/** The card sits to the upper right of this point's projection on the viewport. */
		FVector AnchorLocation = FVector::ZeroVector;
		FString Result;
		FColor ResultColor = FColor::White;
		/** Follows Result on its line, in gray: the corridor the plan came from, or how many corridors were tried when it failed. */
		FString Corridor;
		TArray<TPair<FString, FString>> Rows;
	};

	/**
	 * Draws the plan card as canvas text, so it keeps its size at any zoom and its backdrop keeps it readable over the navmesh. The
	 * card is set when the proxy is created and drawn by the debug draw service, both on the game thread.
	 */
	class FPlanCardDrawDelegateHelper final : public FDebugDrawDelegateHelper
	{
	public:
		/** InComponent is the component the card belongs to, read when the card is drawn, so a view that hides the component hides the card. */
		void SetCard(TOptional<FPlanCard> InCard, const UPrimitiveComponent* const InComponent)
		{
			Card = MoveTemp(InCard);
			Component = InComponent;
		}

	protected:
		virtual void DrawDebugLabels(UCanvas* Canvas, APlayerController* PlayerController) override;

	private:
		TOptional<FPlanCard> Card;
		TWeakObjectPtr<const UPrimitiveComponent> Component;
	};
}
#endif // UE_ENABLE_DEBUG_DRAWING

/** Draws one ANavDrivablePathTestingActor's plan; the proxy copies everything it draws when it is created, on the game thread. */
UCLASS(ClassGroup = Debug)
class UNavDrivablePathTestRenderingComponent : public UDebugDrawComponent
{
	GENERATED_BODY()

protected:
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;

#if UE_ENABLE_DEBUG_DRAWING
	virtual FDebugRenderSceneProxy* CreateDebugSceneProxy() override;
	/** Drops the plan card with the render state, so a component hidden in the editor shows none. */
	virtual void DestroyRenderState_Concurrent() override;
	virtual FDebugDrawDelegateHelper& GetDebugDrawDelegateHelper() override
	{
		return PlanCardDelegateHelper;
	}

private:
	UE::NavDrivablePath::Private::FPlanCardDrawDelegateHelper PlanCardDelegateHelper;
#endif // UE_ENABLE_DEBUG_DRAWING
};
