// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Containers/UnrealString.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#if !UE_BUILD_SHIPPING_WITH_EDITOR && WITH_EDITORONLY_DATA 

class UObject;
class FJsonObject;

namespace UE
{
	COREUOBJECT_API bool PatchInstanceDataObject(TObjectPtr<UObject>& IDO, TObjectPtr<UObject>& Owner);
}

#endif // !UE_BUILD_SHIPPING_WITH_EDITOR && WITH_EDITORONLY_DATA 