// Copyright Epic Games, Inc. All Rights Reserved.
#include "SubsonicEventHandlerFactory.h"

#include "SubsonicEventHandler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicEventHandlerFactory)


USubsonicEventHandlerFactory::USubsonicEventHandlerFactory(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	bCreateNew = true;
	bEditorImport = false;
	bEditAfterNew = true;

	SupportedClass = USubsonicEventHandler::StaticClass();
}

UObject* USubsonicEventHandlerFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags InFlags, UObject* InContext, FFeedbackContext* InFeedbackContext)
{
	return NewObject<USubsonicEventHandler>(InParent, InName, InFlags);
}
