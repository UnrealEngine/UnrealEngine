// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "BlendProfileStandalone.h"
#include "Factories/Factory.h"
#include "Widgets/SWindow.h"

#include "BlendProfileStandaloneFactory.generated.h"

class USkeleton;

UCLASS()
class UBlendProfileStandaloneFactory : public UFactory
{
	GENERATED_BODY()

public:
	UBlendProfileStandaloneFactory();

	// UFactory interface
	UObject* FactoryCreateNew(UClass* Class, UObject* InParent, FName Name, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual bool ConfigureProperties() override;

	// The type of the new blend profile
	UPROPERTY(EditAnywhere, Category = BlendProfile)
	EBlendProfileStandaloneType BlendProfileType;

	// The skeleton the new blend profile's hierarchy is built from
	UPROPERTY(EditAnywhere, Category = BlendProfile)
	TObjectPtr<USkeleton> Skeleton;

private:
	bool ConfigureBlendProfileType();

	bool ConfigureBlendProfileHierarchy();

	TSharedPtr<SWindow> PickerWindow;
};
