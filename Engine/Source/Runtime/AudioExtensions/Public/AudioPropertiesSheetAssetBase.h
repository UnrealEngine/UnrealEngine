// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Delegates/IDelegateInstance.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "AudioPropertiesSheetAssetBase.generated.h"

UCLASS(Abstract)
class AUDIOEXTENSIONS_API UAudioPropertiesSheetAssetBase : public UObject
{
	GENERATED_BODY()

public: 
#if WITH_EDITOR
	UFUNCTION(BlueprintCallable, BlueprintPure=false, Category="AudioProperties")
	virtual bool CopyToObjectProperties(UObject* TargetObject) const { return false; };

	virtual FDelegateHandle BindPropertiesCopyToSheetChanges(UObject* TargetObject) { return FDelegateHandle(); };
	virtual void UnbindCopyFromPropertySheetChanges(UObject* ObjectToUnbind) {};
#endif
};