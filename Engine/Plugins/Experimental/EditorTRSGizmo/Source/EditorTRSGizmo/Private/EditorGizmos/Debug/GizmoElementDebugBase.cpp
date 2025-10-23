// Copyright Epic Games, Inc. All Rights Reserved.

#include "GizmoElementDebugBase.h"

#include "BaseGizmos/GizmoElementGroup.h"
#include "BaseGizmos/GizmoUtil.h"
#include "GizmoElementDebugProvider.h"

UGizmoElementDebugBase::UGizmoElementDebugBase()
{
	Material = static_cast<UMaterialInterface*>(StaticLoadObject(
		UMaterialInterface::StaticClass(),
		nullptr,
		TEXT("/Engine/EditorMaterials/WidgetVertexColorMaterial.WidgetVertexColorMaterial"),
		nullptr,
		LOAD_None,
		nullptr));	
}

bool UGizmoElementDebugBase::UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const
{
	constexpr FGizmoElementAccessor Accessor;
	return Accessor.UpdateRenderState(*const_cast<UGizmoElementBase*>(InElement), InRenderAPI, InLocalCenter, InOutRenderState);
}

FLinearColor UGizmoElementDebugBase::GetElementColor(const UGizmoElementBase* InElement) const
{
	if (!ensure(InElement))
	{
		return FLinearColor::White;
	}

	switch (InElement->GetElementInteractionState())
	{
	case EGizmoElementInteractionState::None:
		return InElement->GetVertexColor();

	case EGizmoElementInteractionState::Hovering:
		return InElement->GetHoverVertexColor();

	case EGizmoElementInteractionState::Interacting:
		return InElement->GetInteractVertexColor();

	case EGizmoElementInteractionState::Selected:
		return InElement->GetSelectVertexColor();

	case EGizmoElementInteractionState::Subdued:
		return InElement->GetSubdueVertexColor();

	case EGizmoElementInteractionState::Max:
	default:
		return FLinearColor::White;
	}
}

TObjectPtr<const UMaterialInterface> UGizmoElementDebugBase::GetMaterial() const
{
	return Material;
}

TSubclassOf<UGizmoElementBase> UGizmoElementGroupDebug::GetSupportedElementClass() const
{
	return UGizmoElementGroupBase::StaticClass();
}

void UGizmoElementGroupDebug::DrawHitGeometry(const UGizmoElementBase* InElement, const UGizmoElementDebugProvider* InDebugProvider, IToolsContextRenderAPI* InRenderAPI, const UGizmoElementBase::FRenderTraversalState& InRenderState, const FLinearColor& InColor) const
{
	if (!ensure(InElement)
		|| !ensure(InDebugProvider)
		|| !ensure(InRenderAPI))
	{
		return;
	}
	
	const UGizmoElementGroupBase* GroupElement = Cast<UGizmoElementGroupBase>(InElement);
	if (!ensure(GroupElement))
	{
		return;
	}

	UGizmoElementBase::FRenderTraversalState CurrentRenderState(InRenderState);
	if (UpdateRenderStateInternal(GroupElement, InRenderAPI, FVector::ZeroVector, CurrentRenderState))
	{
		constexpr FGizmoElementAccessor Accessor;
		for (const TObjectPtr<UGizmoElementBase>& Element : Accessor.GetSubElements(*InElement))
		{
			if (Element && Element->GetEnabled() && Element->GetHittableState())
			{
				InDebugProvider->DrawHitGeometry(Element, InRenderAPI, CurrentRenderState, InColor);
			}
		}
	}
}

bool UGizmoElementGroupDebug::UpdateRenderState(const UGizmoElementBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const
{
	const UGizmoElementGroupBase* GroupElement = Cast<UGizmoElementGroupBase>(InElement);
	if (!ensure(GroupElement))
	{
		return false;
	}
	
	return UpdateRenderStateInternal(GroupElement, InRenderAPI, InLocalCenter, InOutRenderState);
}

bool UGizmoElementGroupDebug::UpdateRenderStateInternal(const UGizmoElementGroupBase* InElement, IToolsContextRenderAPI* InRenderAPI, const FVector& InLocalCenter, UGizmoElementBase::FRenderTraversalState& InOutRenderState) const
{
	constexpr FGizmoElementAccessor Accessor;
	const bool bResult = Accessor.UpdateRenderState(*const_cast<UGizmoElementGroupBase*>(InElement), InRenderAPI, InLocalCenter, InOutRenderState);

	// Copy/Paste from UGizmoElementGroupBase::ApplyUniformConstantScaleToTransform
	auto ScaleTransform = [](double PixelToWorldScale, bool bConstantScale, FTransform& InOutLocalToWorldTransform)
	{
		double Scale = InOutLocalToWorldTransform.GetScale3D().X;
		if (bConstantScale)
		{
			Scale *= PixelToWorldScale;
		}
		InOutLocalToWorldTransform.SetScale3D(FVector(Scale, Scale, Scale));
	};

	ScaleTransform(InOutRenderState.PixelToWorldScale, InElement->GetConstantScale(), InOutRenderState.LocalToWorldTransform);

	return bResult;
}
