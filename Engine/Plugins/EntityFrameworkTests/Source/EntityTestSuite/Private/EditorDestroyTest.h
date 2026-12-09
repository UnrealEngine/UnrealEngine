// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "EditorDestroyTest.generated.h"

/** Simple holder used by the EditorDestroy reference-elimination unit test.
 *  TObjectPtr<UObject> is a plain nullable UPROPERTY that FArchiveReplaceObjectRef
 *  can find and null — avoids TNonNullPtr invariant complications. */
UCLASS()
class UEntityReferenceHolder : public UObject
{
	GENERATED_BODY()
public:
	UPROPERTY()
	TObjectPtr<UObject> ReferencedEntity;
};
