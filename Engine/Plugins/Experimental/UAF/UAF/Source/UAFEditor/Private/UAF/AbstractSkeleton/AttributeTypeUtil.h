// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::UAF::Editor
{
	FText GetAttributeDisplayText(const UScriptStruct* InStruct);
	FLinearColor GetAttributeDisplayColor(const UScriptStruct* InStruct);
}
