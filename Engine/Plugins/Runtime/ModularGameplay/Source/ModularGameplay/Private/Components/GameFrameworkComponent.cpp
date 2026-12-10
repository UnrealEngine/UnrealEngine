// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/GameFrameworkComponent.h"

#if WITH_EDITOR
#include "Internationalization/Internationalization.h"
#include "Internationalization/Text.h"
#include "Misc/DataValidation.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameFrameworkComponent)

#define LOCTEXT_NAMESPACE "GameFrameworkComponent"

UGameFrameworkComponent::UGameFrameworkComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bAutoActivate = false;
}

bool UGameFrameworkComponent::HasAuthority() const
{
	AActor* Owner = GetOwner();
	check(Owner);
	return Owner->HasAuthority();
}

FTimerManager& UGameFrameworkComponent::GetWorldTimerManager() const
{
	AActor* Owner = GetOwner();
	check(Owner);
	return Owner->GetWorldTimerManager();
}

#if WITH_EDITOR

EDataValidationResult UGameFrameworkComponent::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);

	const AActor* Owner = GetOwner();
	const TSubclassOf<AActor> ExpectedOwnerClass = GetExpectedOwnerClass();
	if (Owner != nullptr && ExpectedOwnerClass != nullptr && !Owner->IsA(ExpectedOwnerClass))
	{
		FFormatNamedArguments Arguments;
		Arguments.Add(TEXT("ComponentName"), FText::FromString(GetPathName()));
		Arguments.Add(TEXT("ComponentClass"), FText::FromString(GetClass()->GetName()));
		Arguments.Add(TEXT("ExpectedOwnerClass"), FText::FromString(ExpectedOwnerClass->GetName()));
		Arguments.Add(TEXT("OwnerClass"), FText::FromString(Owner->GetClass()->GetName()));

		Context.AddError(FText::Format(LOCTEXT("Validation_Message_GameFrameworkComponentOwnerMismatch", "{ComponentName} : {ComponentClass} must be owned by a {ExpectedOwnerClass} but is owned by a {OwnerClass}."), Arguments));

		Result = EDataValidationResult::Invalid;
	}

	return Result;
}

#endif // WITH_EDITOR

#undef LOCTEXT_NAMESPACE
