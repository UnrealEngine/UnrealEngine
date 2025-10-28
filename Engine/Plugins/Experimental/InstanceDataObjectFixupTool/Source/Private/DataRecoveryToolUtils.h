// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "PropertyPath.h"
#include "UObject/PropertyStateTracking.h"
#include "UObject/PropertyPathName.h"
#include "UObject/PropertyBagRepository.h"

namespace UE::DataRecoveryTool::Utils
{
	inline TObjectPtr<UObject> GetInstanceDataObjectFromSelectedClassPath(const FTopLevelAssetPath& ClassPath, TObjectPtr<UObject>* OutOwner = nullptr)
	{
		const UClass* LoadedClass = Cast<UClass>(StaticLoadObject(UClass::StaticClass(), nullptr, ClassPath.ToString()));

		const UObject* FoundInstance = FPropertyBagRepository::Get().FindFirstInstanceThatNeedsFixup(LoadedClass);

		if (OutOwner)
		{
			*OutOwner = const_cast<UObject*>(FoundInstance);
		}

		return FoundInstance ? FPropertyBagRepository::Get().FindInstanceDataObject(FoundInstance) : nullptr;
	}

	
}
