// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoElementArrowHeadDebug.h"

#include "BaseGizmos/GizmoElementArrowHead.h"

TSubclassOf<UGizmoElementBase> UGizmoElementArrowHeadDebug::GetSupportedElementClass() const
{
	return UGizmoElementArrowHead::StaticClass();
}

void UGizmoElementArrowHeadDebug::DrawHitGeometry(const UGizmoElementBase* InElement, const UGizmoElementDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor) const
{
	if (!ensure(InRenderAPI)
		|| !ensure(InElement))
	{
		return;
	}

	if (!InElement->GetHittableState() || !InElement->GetEnabled())
	{
		return;
	}

	const UGizmoElementArrowHead* ArrowHeadElement = Cast<UGizmoElementArrowHead>(InElement);
	if (!ensure(ArrowHeadElement))
	{
		return;
	}

	const UMaterialInterface* Mtl = GetMaterial();
	if (!ensure(Mtl))
	{
		return;
	}

	UGizmoElementBase::FRenderTraversalState CurrentRenderState(InRenderState);
	UpdateRenderState(InElement, InRenderAPI, FVector::ZeroVector, CurrentRenderState);

	Super::DrawHitGeometry(InElement, InDebugProvider, InRenderAPI, CurrentRenderState, InColor);
}

bool UGizmoElementArrowHeadDebug::UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const
{
	const UGizmoElementArrowHead* ArrowHeadElement = Cast<UGizmoElementArrowHead>(InElement);
	if (!ensure(ArrowHeadElement))
	{
		return false;
	}

	const FVector LocalCenter = ArrowHeadElement->GetCenter();

	return UpdateRenderStateInternal(ArrowHeadElement, InRenderAPI, LocalCenter, InOutRenderState);
}
