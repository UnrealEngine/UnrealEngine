// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseVM/VVMVerseSubobjectBase.h"
#include "VerseVM/VVMVerseAccessSpecifier.h"

#include "SceneGraphToolsetTestTypes.generated.h"

/** Transient inspection fixtures; never used by the tools or authored assets. */
UCLASS()
class USceneGraphToolsetTestObject : public UBaseVerseSubobject
{
	GENERATED_BODY()

public:
	USceneGraphToolsetTestObject()
	{
		UE::AccessSpecifier::SetOwningFieldAccessSpecifier(this, FVerseAccessSpecifier(EVerseAccessLevel::Public));
	}

	UPROPERTY()
	int32 TestValue = 7;
};
