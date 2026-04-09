// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimSequenceTransformProviderFactories.h"
#include "Animation/AnimSequenceTransformProviderData.h"

UAnimSequenceTransformProviderLayerStackFactory::UAnimSequenceTransformProviderLayerStackFactory()
{
	SupportedClass = UAnimSequenceTransformProviderLayerStack::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UAnimSequenceTransformProviderLayerStackFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UAnimSequenceTransformProviderLayerStack>(InParent, Class, Name, Flags);
}

UAnimSequenceTransformProviderSequenceListFactory::UAnimSequenceTransformProviderSequenceListFactory()
{
	SupportedClass = UAnimSequenceTransformProviderSequenceList::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UAnimSequenceTransformProviderSequenceListFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UAnimSequenceTransformProviderSequenceList>(InParent, Class, Name, Flags);
}

UAnimSequenceTransformProviderBlendSpaceListFactory::UAnimSequenceTransformProviderBlendSpaceListFactory()
{
	SupportedClass = UAnimSequenceTransformProviderBlendSpaceList::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UAnimSequenceTransformProviderBlendSpaceListFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UAnimSequenceTransformProviderBlendSpaceList>(InParent, Class, Name, Flags);
}
