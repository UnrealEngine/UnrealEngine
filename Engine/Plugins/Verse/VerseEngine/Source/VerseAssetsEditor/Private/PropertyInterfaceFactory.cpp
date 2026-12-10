// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PropertyInterfaceFactory.h"

#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/MessageDialog.h"
#include "PropertyInterfaceBlueprint.h"
#include "PropertyInterface/PropertyInterface.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PropertyInterfaceFactory)

#define LOCTEXT_NAMESPACE "ObjectDataBlueprintFactory"

UPropertyInterfaceFactory::UPropertyInterfaceFactory()
{
	bCreateNew = true;
	bEditAfterNew = true;
	SupportedClass = UPropertyInterfaceBlueprint::StaticClass();
}

FText UPropertyInterfaceFactory::GetDisplayName() const
{
	return LOCTEXT("PropertyInterface", "Property Interface");
}

FText UPropertyInterfaceFactory::GetToolTip() const
{
	return LOCTEXT("PropertyInterfaceFactoryTooltip", "Object that act as an interface between Verse and clients systems, like UMG.");
}

FString UPropertyInterfaceFactory::GetDefaultNewAssetName() const
{
	return FString(TEXT("NewPropertyInterface"));
}

bool UPropertyInterfaceFactory::ShouldShowInNewMenu() const
{
	return true;
}

UObject* UPropertyInterfaceFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn, FName CallingContext)
{
	check(Class->IsChildOf(UPropertyInterfaceBlueprint::StaticClass()));
	UClass* CurrentParentClass = UPropertyInterface::StaticClass();
	return CastChecked<UPropertyInterfaceBlueprint>(FKismetEditorUtilities::CreateBlueprint(CurrentParentClass, InParent, Name, EBlueprintType::BPTYPE_Normal, UPropertyInterfaceBlueprint::StaticClass(), UPropertyInterfaceGeneratedClass::StaticClass(), CallingContext));
}

UObject* UPropertyInterfaceFactory::FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return FactoryCreateNew(Class, InParent, Name, Flags, Context, Warn, NAME_None);
}

#undef LOCTEXT_NAMESPACE

