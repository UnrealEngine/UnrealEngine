// Copyright Epic Games, Inc. All Rights Reserved.

#include "Modifiers/ActorModifierLookAtModifier.h"

#include "ActorModifierTypes.h"
#include "GameFramework/Actor.h"
#include "Misc/ITransaction.h"
#include "Shared/ActorModifierTransformShared.h"

#define LOCTEXT_NAMESPACE "ActorModifierLookAtModifier"

void UActorModifierLookAtModifier::OnModifierAdded(EActorModifierCoreEnableReason InReason)
{
	Super::OnModifierAdded(InReason);

	AddExtension<FActorModifierTransformUpdateExtension>(this);

	if (FActorModifierSceneTreeUpdateExtension* SceneExtension = GetExtension<FActorModifierSceneTreeUpdateExtension>())
	{
		SceneExtension->TrackSceneTree(0, &ReferenceActor);
	}

	bDeprecatedPropertiesMigrated = true;
}

void UActorModifierLookAtModifier::OnModifierEnabled(EActorModifierCoreEnableReason InReason)
{
	Super::OnModifierEnabled(InReason);
	
	if (UActorModifierTransformShared* LayoutShared = GetShared<UActorModifierTransformShared>(true))
	{
		LayoutShared->SaveActorState(this, GetModifiedActor());
	}
}

void UActorModifierLookAtModifier::OnModifierDisabled(EActorModifierCoreDisableReason InReason)
{
	Super::OnModifierDisabled(InReason);

	if (UActorModifierTransformShared* LayoutShared = GetShared<UActorModifierTransformShared>(false))
	{
		LayoutShared->RestoreActorState(this, GetModifiedActor());
	}
}

void UActorModifierLookAtModifier::Apply()
{
	AActor* const ModifyActor = GetModifiedActor();

	const AActor* LookActor = ReferenceActor.ReferenceActorWeak.Get();
	if (!IsValid(LookActor))
	{
		Next();
		return;
	}

	auto LookAtDirection = [this, ModifyActor, LookActor]() -> FVector
	{
		FVector OutDirection = bFlipAxis
			? LookActor->GetActorLocation() - ModifyActor->GetActorLocation()
			: ModifyActor->GetActorLocation() - LookActor->GetActorLocation();

		OutDirection.Normalize();
		if (OutDirection.SizeSquared() < 0.5f)
		{
			// Assert possible if OutDirection is not normalized.
			OutDirection = FVector(1, 0, 0);
		}

		return OutDirection;
	};

	auto NormalOffset = [this, ModifyActor](const FQuat& InNewRotation) -> FQuat
	{
		FQuat OutNormal = bFlipAxis
			? InNewRotation - ModifyActor->GetActorRotation().Quaternion()
			: ModifyActor->GetActorRotation().Quaternion() - InNewRotation;

		OutNormal.Normalize();

		return OutNormal;
	};

	FMatrix NewRotation = FRotationMatrix::Identity;
		
	switch (Axis)
	{
		case EActorModifierAlignment::Horizontal:
			NewRotation = FRotationMatrix::MakeFromX(LookAtDirection());
			break;
		case EActorModifierAlignment::Vertical:
			NewRotation = FRotationMatrix::MakeFromY(LookAtDirection());
			break;
		case EActorModifierAlignment::Depth:
			NewRotation = FRotationMatrix::MakeFromZ(LookAtDirection());
			break;
	}

	ModifyActor->SetActorRotation(NewRotation.ToQuat());

	Next();
}

void UActorModifierLookAtModifier::OnModifiedActorTransformed()
{
	MarkModifierDirty();
}

void UActorModifierLookAtModifier::PostLoad()
{
	if (!bDeprecatedPropertiesMigrated
		&& ReferenceActor.ReferenceContainer == EActorModifierReferenceContainer::Other
		&& ReferenceActor.ReferenceActorWeak == nullptr)
	{
		ReferenceActor.ReferenceContainer = EActorModifierReferenceContainer::Other;
		ReferenceActor.ReferenceActorWeak = ReferenceActorWeak;
		ReferenceActor.bSkipHiddenActors = false;

		bDeprecatedPropertiesMigrated = true;
	}
	
	Super::PostLoad();
}

#if WITH_EDITOR
void UActorModifierLookAtModifier::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName MemberName = PropertyChangedEvent.GetMemberPropertyName();
	
	static const FName ReferenceActorPropertyName = GET_MEMBER_NAME_CHECKED(UActorModifierLookAtModifier, ReferenceActor);
	static const FName FlipAxisPropertyName = GET_MEMBER_NAME_CHECKED(UActorModifierLookAtModifier, bFlipAxis);
	static const FName AxisPropertyName = GET_MEMBER_NAME_CHECKED(UActorModifierLookAtModifier, Axis);
	
	if (MemberName == ReferenceActorPropertyName)
	{
		OnReferenceActorChanged();
	}
	else if (MemberName == AxisPropertyName
		|| MemberName == FlipAxisPropertyName)
	{
		MarkModifierDirty();
	}
}

void UActorModifierLookAtModifier::PostTransacted(const FTransactionObjectEvent& TransactionEvent)
{
	OnReferenceActorChanged();
	
	Super::PostTransacted(TransactionEvent);
}
#endif // WITH_EDITOR

void UActorModifierLookAtModifier::SetReferenceActor(const FActorModifierSceneTreeActor& InReferenceActor)
{
	if (ReferenceActor == InReferenceActor)
	{
		return;
	}
	
	ReferenceActor = InReferenceActor;
	OnReferenceActorChanged();
}

void UActorModifierLookAtModifier::OnReferenceActorChanged()
{
	if (ReferenceActor.ReferenceActorWeak.Get() == GetModifiedActor())
	{
		ReferenceActor.ReferenceActorWeak = nullptr;
	}

	if (const FActorModifierSceneTreeUpdateExtension* SceneExtension = GetExtension<FActorModifierSceneTreeUpdateExtension>())
	{
		SceneExtension->CheckTrackedActorUpdate(0);
	}
}

void UActorModifierLookAtModifier::SetAxis(const EActorModifierAlignment InAxis)
{
	Axis = InAxis;

	MarkModifierDirty();
}

void UActorModifierLookAtModifier::SetFlipAxis(const bool bInFlipAxis)
{
	bFlipAxis = bInFlipAxis;

	MarkModifierDirty();
}

void UActorModifierLookAtModifier::OnModifierCDOSetup(FActorModifierCoreMetadata& InMetadata)
{
	Super::OnModifierCDOSetup(InMetadata);

	InMetadata.SetName(TEXT("LookAt"));
	InMetadata.SetCategory(TEXT("Layout"));
#if WITH_EDITOR
	InMetadata.SetDescription(LOCTEXT("ModifierDescription", "Rotates an actor to face another actor"));
#endif
}

void UActorModifierLookAtModifier::OnTransformUpdated(AActor* InActor, bool bInParentMoved)
{
	if (InActor && InActor == ReferenceActor.ReferenceActorWeak.Get())
	{
		MarkModifierDirty();
	}
}

void UActorModifierLookAtModifier::OnSceneTreeTrackedActorChanged(int32 InIdx, AActor* InPreviousActor, AActor* InNewActor)
{
	Super::OnSceneTreeTrackedActorChanged(InIdx, InPreviousActor, InNewActor);
	
	if (InNewActor == GetModifiedActor())
	{
		OnReferenceActorChanged();
		return;
	}

	// Untrack reference actor
	if (FActorModifierTransformUpdateExtension* TransformExtension = GetExtension<FActorModifierTransformUpdateExtension>())
	{
		TransformExtension->UntrackActor(InPreviousActor);
		TransformExtension->TrackActor(InNewActor, true);
	}

	MarkModifierDirty();
}

#undef LOCTEXT_NAMESPACE
