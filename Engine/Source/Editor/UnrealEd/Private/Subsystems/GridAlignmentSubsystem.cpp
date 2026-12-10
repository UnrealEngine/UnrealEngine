// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Subsystems/GridAlignmentSubsystem.h"

#include "Editor.h"
#include "ScopedTransaction.h"
#include "Selection.h"

FTransform UGridAlignmentSubsystem::GetGridTransformOffset() const
{
	if (bCustomGridAlignEnabled && CustomGridTransformOffset.IsSet())
	{
		return CustomGridTransformOffset.GetValue();
	}
	if (ContextualGridTransformOffset.IsSet())
	{
		return ContextualGridTransformOffset.GetValue();
	}
	return FTransform::Identity;
}

bool UGridAlignmentSubsystem::HasGridTransformOffset() const
{
	return (bCustomGridAlignEnabled && CustomGridTransformOffset.IsSet())
		|| ContextualGridTransformOffset.IsSet();
}

void UGridAlignmentSubsystem::ResetGridTransformOffset()
{
	bCustomGridAlignEnabled = false;
	CustomGridTransformOffset.Reset();
	BroadcastGridChanged();
}

void UGridAlignmentSubsystem::SetContextualGridTransformOffset(const FTransform& InTransform)
{
	ContextualGridTransformOffset = FTransform(InTransform.GetRotation(), InTransform.GetTranslation(), FVector::OneVector);
	BroadcastGridChanged();
}

void UGridAlignmentSubsystem::ClearContextualGridTransformOffset()
{
	ContextualGridTransformOffset.Reset();
	BroadcastGridChanged();
}

bool UGridAlignmentSubsystem::IsGridAlignEnabled() const
{
	return bCustomGridAlignEnabled;
}

void UGridAlignmentSubsystem::SetGridAlignEnabled(bool bEnabled)
{
	bCustomGridAlignEnabled = bEnabled;
	BroadcastGridChanged();
}

void UGridAlignmentSubsystem::SetCustomGridTransformOffset(const FTransform& InTransform)
{
	CustomGridTransformOffset = FTransform(InTransform.GetRotation(), InTransform.GetTranslation(), FVector::OneVector);
	bCustomGridAlignEnabled = true;
	BroadcastGridChanged();
}

FTransform UGridAlignmentSubsystem::GetCustomGridTransformOffset() const
{
	return CustomGridTransformOffset.Get(FTransform::Identity);
}

void UGridAlignmentSubsystem::AlignSelectedActorsUpVectorToGrid()
{
	const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "AlignUpVectorToGrid", "Align Up Vector to Grid"));

	const FQuat GridRotation = GetGridTransformOffset().GetRotation();
	const FVector GridUp = GridRotation.GetUpVector();

	if (!GEditor)
	{
		return;
	}

	for (FSelectionIterator SelectionIterator(GEditor->GetSelectedActorIterator()); SelectionIterator; ++SelectionIterator)
	{
		AActor* Actor = Cast<AActor>(*SelectionIterator);
		if (!Actor)
		{
			continue;
		}

		const FQuat ActorRotation = Actor->GetActorQuat();
		const FVector ActorUp = ActorRotation.GetUpVector();

		if (FVector::Coincident(ActorUp, GridUp))
		{
			continue;
		}

		Actor->Modify();

		FQuat AlignRotation;
		if (FVector::Parallel(ActorUp, GridUp))
		{
			// Anti-parallel case: rotate 180 degrees around the actor's world-space forward vector to flip the up axis.
			const FVector ActorForward = ActorRotation.GetForwardVector();
			AlignRotation = FQuat(ActorForward, UE_PI);
		}
		else
		{
			AlignRotation = FQuat::FindBetweenNormals(ActorUp, GridUp);
		}
		Actor->SetActorRotation((AlignRotation * ActorRotation).Rotator());
	}
}

void UGridAlignmentSubsystem::AlignSelectedActorsRotationToGrid()
{
	const FScopedTransaction Transaction(NSLOCTEXT("UnrealEd", "AlignRotationToGrid", "Align Rotation to Grid"));

	const FQuat GridRotation = GetGridTransformOffset().GetRotation();

	if (!GEditor)
	{
		return;
	}

	for (FSelectionIterator SelectionIterator(GEditor->GetSelectedActorIterator()); SelectionIterator; ++SelectionIterator)
	{
		AActor* Actor = Cast<AActor>(*SelectionIterator);
		if (!Actor)
		{
			continue;
		}

		Actor->Modify();
		Actor->SetActorRotation(GridRotation.Rotator());
	}
}

UGridAlignmentSubsystem* UGridAlignmentSubsystem::Get(const UObject* WorldContextObject)
{
	if (WorldContextObject)
	{
		if (UWorld* World = WorldContextObject->GetWorld())
		{
			return World->GetSubsystem<UGridAlignmentSubsystem>();
		}
	}
	return nullptr;
}

TOptional<FTransform> UGridAlignmentSubsystem::GetGridTransformOffsetForWorld(UWorld* InWorld)
{
	if (InWorld)
	{
		if (const UGridAlignmentSubsystem* Subsystem = InWorld->GetSubsystem<UGridAlignmentSubsystem>())
		{
			if (Subsystem->HasGridTransformOffset())
			{
				return Subsystem->GetGridTransformOffset();
			}
		}
	}
	return {};
}

void UGridAlignmentSubsystem::BroadcastGridChanged()
{
	GridTransformOffsetChangedDelegate.Broadcast();
	OnGridTransformOffsetChangedDynamic.Broadcast(GetGridTransformOffset());
	if (GEditor)
	{
		GEditor->RedrawLevelEditingViewports();
	}
}

bool UGridAlignmentSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// Only create for the main editor world, not for preview worlds (Blueprint editor, Static Mesh editor, etc.)
	return WorldType == EWorldType::Editor;
}
