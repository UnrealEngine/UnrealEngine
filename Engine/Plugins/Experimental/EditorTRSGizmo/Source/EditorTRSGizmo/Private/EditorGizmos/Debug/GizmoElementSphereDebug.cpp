// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoElementSphereDebug.h"

#include "BaseGizmos/GizmoElementSphere.h"
#include "BaseGizmos/GizmoUtil.h"
#include "PrimitiveDrawingUtils.h"
#include "SceneManagement.h"

TSubclassOf<UGizmoElementBase> UGizmoElementSphereDebug::GetSupportedElementClass() const
{
	return UGizmoElementSphere::StaticClass();
}

void UGizmoElementSphereDebug::DrawHitGeometry(const UGizmoElementBase* InElement, const UGizmoElementDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor) const
{
	if (!ensure(InRenderAPI)
		|| !ensure(InElement))
	{
		return;
	}

	if (!InElement->GetHittableState())
	{
		return;
	}

	const UGizmoElementSphere* SphereElement = Cast<UGizmoElementSphere>(InElement);
	if (!ensure(SphereElement))
	{
		return;
	}

	const UMaterialInterface* Mtl = GetMaterial();
	if (!ensure(Mtl))
	{
		return;
	}

	UGizmoElementBase::	FRenderTraversalState CurrentRenderState(InRenderState);
	UpdateRenderState(InElement, InRenderAPI, FVector::ZeroVector, CurrentRenderState);

	const FVector WorldCenter = CurrentRenderState.LocalToWorldTransform.GetTranslation();
	const double PixelHitThresholdAdjust = CurrentRenderState.PixelToWorldScale * SphereElement->GetPixelHitDistanceThreshold();
	const double Scale = CurrentRenderState.LocalToWorldTransform.GetScale3D().X;
	const double WorldExtent = Scale * SphereElement->GetRadius() + PixelHitThresholdAdjust;

	DrawSphere(
		InRenderAPI->GetPrimitiveDrawInterface(),
		WorldCenter,
		CurrentRenderState.LocalToWorldTransform.Rotator(),
		WorldExtent * CurrentRenderState.LocalToWorldTransform.GetScale3D(),
		SphereElement->GetNumSides(),
		SphereElement->GetNumSides(),
		Mtl->GetRenderProxy(),
		SDPG_World);
}

bool UGizmoElementSphereDebug::UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const
{
	const UGizmoElementSphere* SphereElement = Cast<UGizmoElementSphere>(InElement);
	if (!ensure(SphereElement))
	{
		return false;
	}

	return UpdateRenderStateInternal(SphereElement, InRenderAPI, InLocalCenter, InOutRenderState);
}

bool UGizmoElementSphereDebug::UpdateRenderStateInternal(const UGizmoElementSphere* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const
{
	const FVector LocalCenter = InElement->GetCenter();

	constexpr FGizmoElementAccessor Accessor;
	return Accessor.UpdateRenderState(*const_cast<UGizmoElementSphere*>(InElement), InRenderAPI, LocalCenter, InOutRenderState);
}
