// Copyright Epic Games, Inc. All Rights Reserved.

#include "DeltaViewportExtensions/PCGPointEditViewportExtension.h"

#define LOCTEXT_NAMESPACE "PCGPointEditViewportExtension"

namespace PCG::PointEditDelta::Constants
{
	constexpr FLinearColor SelectedColor(1.0f, 0.8f, 0.3f, 0.5f);
	constexpr FLinearColor NormalColor(0.75f, 0.45f, 0.0f, 0.3f);
}

FLinearColor FPCGPointEditViewportExtension::GetDisplayColor(const bool bIsSelected) const
{
	return bIsSelected ? PCG::PointEditDelta::Constants::SelectedColor : PCG::PointEditDelta::Constants::NormalColor;
}

FTransform FPCGPointEditViewportExtension::GetDisplayTransform(const FTransform& SourceElementTransform, const FConstStructView DeltaStruct) const
{
	if (const FPCGPointEditDelta* EditDelta = DeltaStruct.GetPtr<const FPCGPointEditDelta>())
	{
		return EditDelta->TransformOverride;
	}

	return SourceElementTransform;
}

bool FPCGPointEditViewportExtension::ApplyGizmoTransform(const FTransform& NewTransform, TInstancedStruct<FPCGDeltaBase>& DeltaStruct, int32 ElementIndex) const
{
	if (FPCGPointEditDelta* EditDelta = DeltaStruct.GetMutablePtr<FPCGPointEditDelta>())
	{
		EditDelta->TransformOverride = NewTransform;
		return true;
	}

	return false;
}

void FPCGPointEditViewportExtension::CreateNewDelta(
	const FPCGDeltaKey& DeltaKey,
	FPCGDeltaCollection& Collection,
	const FTransform& OriginalTransform,
	const FTransform& NewTransform,
	const FPCGDeltaCreateContext& Context) const
{
	FPCGPointEditDelta NewDelta;
	NewDelta.OriginalTransform = OriginalTransform;
	NewDelta.TransformOverride = NewTransform;
	NewDelta.Bounds = Context.ComponentBounds;
	NewDelta.bOverridePosition = bOverridePosition;
	NewDelta.bOverrideRotation = bOverrideRotation;
	NewDelta.bOverrideScale = bOverrideScale;

	NewDelta.ElementIndex = Context.OriginalElementIndex;

	Collection.Add(DeltaKey, TInstancedStruct<FPCGPointEditDelta>::Make(MoveTemp(NewDelta)));
}

FText FPCGPointEditViewportExtension::GetCheckboxGroupLabel() const
{
	return LOCTEXT("OverrideLabel", "Override:");
}

FText FPCGPointEditViewportExtension::GetListHeaderLabel() const
{
	return LOCTEXT("EditsHeader", "Edits");
}

FVector FPCGPointEditViewportExtension::GetDisplayVector(const TInstancedStruct<FPCGDeltaBase>& Delta) const
{
	if (const FPCGPointEditDelta* EditDelta = Delta.GetPtr<FPCGPointEditDelta>())
	{
		return EditDelta->TransformOverride.GetLocation();
	}

	return FVector::ZeroVector;
}

void FPCGPointEditViewportExtension::SetDisplayVector(TInstancedStruct<FPCGDeltaBase>& Delta, const FVector& NewValue) const
{
	if (FPCGPointEditDelta* EditDelta = Delta.GetMutablePtr<FPCGPointEditDelta>())
	{
		EditDelta->TransformOverride.SetLocation(NewValue);
	}
}

bool FPCGPointEditViewportExtension::IsManagedDelta(const TInstancedStruct<FPCGDeltaBase>& Delta) const
{
	return Delta.GetPtr<FPCGPointEditDelta>() != nullptr;
}

void FPCGPointEditViewportExtension::SetDeltaOverrideFlags(TInstancedStruct<FPCGDeltaBase>& Delta, bool bPosition, bool bRotation, bool bScale) const
{
	if (FPCGPointEditDelta* EditDelta = Delta.GetMutablePtr<FPCGPointEditDelta>())
	{
		EditDelta->bOverridePosition = bPosition;
		EditDelta->bOverrideRotation = bRotation;
		EditDelta->bOverrideScale = bScale;
	}
}

bool FPCGPointEditViewportExtension::DeltaOverrideFlagsMatch(const TInstancedStruct<FPCGDeltaBase>& Delta, bool bPosition, bool bRotation, bool bScale) const
{
	if (const FPCGPointEditDelta* EditDelta = Delta.GetPtr<FPCGPointEditDelta>())
	{
		return EditDelta->bOverridePosition == bPosition
			&& EditDelta->bOverrideRotation == bRotation
			&& EditDelta->bOverrideScale == bScale;
	}

	return true;
}

int32 FPCGPointEditViewportExtension::GetElementIndex(const TInstancedStruct<FPCGDeltaBase>& Delta) const
{
	if (const FPCGPointEditDelta* EditDelta = Delta.GetPtr<FPCGPointEditDelta>())
	{
		return EditDelta->ElementIndex;
	}

	return INDEX_NONE;
}

#undef LOCTEXT_NAMESPACE
