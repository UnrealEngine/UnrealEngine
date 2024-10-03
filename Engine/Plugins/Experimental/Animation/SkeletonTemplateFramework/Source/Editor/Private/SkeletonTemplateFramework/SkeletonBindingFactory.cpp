// Copyright Epic Games, Inc. All Rights Reserved.

#include "SkeletonTemplateFramework/SkeletonBindingFactory.h"
#include "SkeletonTemplateFramework/SkeletonBinding.h"
#include "UObject/Package.h"

USkeletonBindingFactory::USkeletonBindingFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = USkeletonBinding::StaticClass();
}

bool USkeletonBindingFactory::ConfigureProperties()
{
	return true;
}

UObject* USkeletonBindingFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn, FName CallingContext)
{
	EObjectFlags FlagsToUse = Flags | RF_Public | RF_Standalone | RF_Transactional | RF_LoadCompleted;
	if (InParent == GetTransientPackage())
	{
		FlagsToUse &= ~RF_Standalone;
	}

	USkeletonBinding* NewBinding = NewObject<USkeletonBinding>(InParent, Class, Name, FlagsToUse);

	return NewBinding;
}
