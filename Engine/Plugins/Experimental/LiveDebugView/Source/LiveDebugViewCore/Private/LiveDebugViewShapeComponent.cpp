// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LiveDebugViewShapeComponent.h"

#include "Containers/ArrayView.h"
#include "DebugRenderSceneProxy.h"
#include "EngineDefines.h"
#include "LiveDebugViewDrawing.h"
#include "PrimitiveViewRelevance.h"
#include "SceneView.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LiveDebugViewShapeComponent)

namespace UE::LiveDebugView::Private
{

class FShapeSceneProxy final : public FDebugRenderSceneProxy
{
public:
	explicit FShapeSceneProxy(const UPrimitiveComponent* InComponent)
		: FDebugRenderSceneProxy(InComponent)
	{
	}

	virtual SIZE_T GetTypeHash() const override
	{
		static size_t UniquePointer;
		return reinterpret_cast<size_t>(&UniquePointer);
	}

	// The base proxy reports no relevance, so it would never be asked to draw.
	virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
	{
		FPrimitiveViewRelevance Result;
		Result.bDrawRelevance = Result.bSeparateTranslucency = Result.bNormalTranslucency = IsShown(View);
		Result.bDynamicRelevance = true;
		return Result;
	}
};

bool IsSameShape(const FShape& Left, const FShape& Right)
{
	return Left.Type == Right.Type
		&& Left.A == Right.A
		&& Left.B == Right.B
		&& Left.Extent == Right.Extent
		&& Left.Radius == Right.Radius
		&& Left.Length == Right.Length
		&& Left.HalfAngleDegrees == Right.HalfAngleDegrees
		&& Left.Thickness == Right.Thickness
		&& Left.Color == Right.Color;
}

bool AreSameShapes(TConstArrayView<FShape> Left, TConstArrayView<FShape> Right)
{
	if (Left.Num() != Right.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < Left.Num(); ++Index)
	{
		if (!IsSameShape(Left[Index], Right[Index]))
		{
			return false;
		}
	}
	return true;
}

} // namespace UE::LiveDebugView::Private

ULiveDebugViewShapeComponent::ULiveDebugViewShapeComponent()
{
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	CastShadow = false;
}

void ULiveDebugViewShapeComponent::SetShapes(TArray<UE::LiveDebugView::FShape>&& InShapes)
{
	using namespace UE::LiveDebugView;

	InShapes.RemoveAll([](const FShape& Shape) { return Shape.Type == EShapeType::Text; });

	// Views refresh at their own rate, so most frames bring the same shapes and the proxy is kept.
	if (!Private::AreSameShapes(InShapes, Shapes))
	{
		Shapes = MoveTemp(InShapes);
		MarkRenderStateDirty();
	}
}

bool ULiveDebugViewShapeComponent::HasShapes() const
{
	return !Shapes.IsEmpty();
}

FDebugRenderSceneProxy* ULiveDebugViewShapeComponent::CreateDebugSceneProxy()
{
	using namespace UE::LiveDebugView;

	if (Shapes.IsEmpty())
	{
		return nullptr;
	}

	Private::FShapeSceneProxy* NewSceneProxy = new Private::FShapeSceneProxy(this);
	AddShapesToSceneProxy(Shapes, *NewSceneProxy);
	return NewSceneProxy;
}

FBoxSphereBounds ULiveDebugViewShapeComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	// Shapes are in world space anywhere in the level, and change faster than bounds would be worth recomputing.
	return FBoxSphereBounds(FBox::BuildAABB(FVector::ZeroVector, FVector(HALF_WORLD_MAX)));
}
