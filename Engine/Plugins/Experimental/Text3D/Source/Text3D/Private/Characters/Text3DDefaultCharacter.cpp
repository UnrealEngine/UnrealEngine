// Copyright Epic Games, Inc. All Rights Reserved.

#include "Characters/Text3DDefaultCharacter.h"

FName UText3DDefaultCharacter::GetKerningPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UText3DDefaultCharacter, Kerning);
}

void UText3DDefaultCharacter::SetKerningOverride(bool bInKerningOverride)
{
	if (bKerningOverride == bInKerningOverride)
	{
		return;
	}

	bKerningOverride = bInKerningOverride;
	OnCharacterDataChanged();
}

void UText3DDefaultCharacter::SetKerning(float InKerning)
{
	if (FMath::IsNearlyEqual(Kerning, InKerning))
	{
		return;
	}

	Kerning = InKerning;
	OnCharacterDataChanged();
}

#if WITH_EDITOR
void UText3DDefaultCharacter::PostEditChangeProperty(FPropertyChangedEvent& InEvent)
{
	Super::PostEditChangeProperty(InEvent);

	const FName MemberName = InEvent.GetMemberPropertyName();

	if (MemberName == GET_MEMBER_NAME_CHECKED(UText3DDefaultCharacter, Kerning)
		|| MemberName == GET_MEMBER_NAME_CHECKED(UText3DDefaultCharacter, bKerningOverride))
	{
		OnCharacterDataChanged();
	}
}
#endif

TOptional<float> UText3DDefaultCharacter::GetCharacterKerning() const
{
	return bKerningOverride ? Kerning : TOptional<float>();
}
