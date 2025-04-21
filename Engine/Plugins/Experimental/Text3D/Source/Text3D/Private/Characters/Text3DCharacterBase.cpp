// Copyright Epic Games, Inc. All Rights Reserved.

#include "Characters/Text3DCharacterBase.h"

#include "Text3DComponent.h"

FName UText3DCharacterBase::GetRelativeLocationPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UText3DCharacterBase, RelativeLocation);
}

FName UText3DCharacterBase::GetRelativeRotationPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UText3DCharacterBase, RelativeRotation);
}

FName UText3DCharacterBase::GetRelativeScalePropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UText3DCharacterBase, RelativeScale);
}

FTransform& UText3DCharacterBase::GetTransform(bool bInReset)
{
	if (bInReset)
	{
		Transform = FTransform(RelativeRotation, RelativeLocation, RelativeScale);
	}

	return Transform;
}

void UText3DCharacterBase::SetCharacterMetadata(const FText3DCharacterMetadata& InMetadata)
{
	Metadata = InMetadata;
}

void UText3DCharacterBase::SetRelativeLocation(const FVector& InLocation)
{
	if (RelativeLocation.Equals(InLocation))
	{
		return;
	}

	RelativeLocation = InLocation;
	OnCharacterDataChanged();
}

void UText3DCharacterBase::SetRelativeRotation(const FRotator& InRotation)
{
	if (RelativeRotation.Equals(InRotation))
	{
		return;
	}

	RelativeRotation = InRotation;
	OnCharacterDataChanged();
}

void UText3DCharacterBase::SetRelativeScale(const FVector& InScale)
{
	if (RelativeScale.Equals(InScale))
	{
		return;
	}

	RelativeScale = InScale;
	OnCharacterDataChanged();
}

#if WITH_EDITOR
void UText3DCharacterBase::PostEditUndo()
{
	Super::PostEditUndo();

	OnCharacterDataChanged();
}

void UText3DCharacterBase::PostEditChangeProperty(FPropertyChangedEvent& InEvent)
{
	Super::PostEditChangeProperty(InEvent);

	static const TSet<FName> PropertyNames =
	{
		GET_MEMBER_NAME_CHECKED(UText3DCharacterBase, RelativeLocation),
		GET_MEMBER_NAME_CHECKED(UText3DCharacterBase, RelativeRotation),
		GET_MEMBER_NAME_CHECKED(UText3DCharacterBase, RelativeScale)
	};

	if (PropertyNames.Contains(InEvent.GetMemberPropertyName()))
	{
		OnCharacterDataChanged();
	}
}
#endif

void UText3DCharacterBase::OnCharacterDataChanged() const
{
	if (UText3DComponent* Component = GetTypedOuter<UText3DComponent>())
	{
		constexpr bool bImmediate = true;
		Component->RequestUpdate(EText3DRendererFlags::Layout, bImmediate);
	}
}
