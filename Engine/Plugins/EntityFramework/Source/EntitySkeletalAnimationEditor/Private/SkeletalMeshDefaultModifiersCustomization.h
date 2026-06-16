// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/SkeletalMesh.h"
#include "UObject/WeakObjectPtr.h"

class IDetailLayoutBuilder;

class FSkeletalMeshDefaultModifiersCustomization
{
public:
	static void OnCustomizeMeshDetails(IDetailLayoutBuilder& DetailLayout, TWeakObjectPtr<USkeletalMesh> SkeletalMeshWeak);
};
