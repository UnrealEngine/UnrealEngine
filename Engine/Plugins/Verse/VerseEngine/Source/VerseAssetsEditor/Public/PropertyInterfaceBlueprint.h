// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/Blueprint.h"
#include "PropertyInterface/PropertyInterface.h"

#include "PropertyInterfaceBlueprint.generated.h"

UCLASS(MinimalAPI)
class UPropertyInterfaceBlueprint : public UBlueprint
{
	GENERATED_BODY()

public:
	virtual UClass* GetBlueprintClass() const override
	{
		return UPropertyInterfaceGeneratedClass::StaticClass();
	}

	virtual void GetReparentingRules(TSet<const UClass*>& OutAllowedChildrenOfClasses, TSet<const UClass*>& OutDisallowedChildrenOfClasses) const override
	{
		OutAllowedChildrenOfClasses.Add(UPropertyInterfaceBlueprint::StaticClass());
	}

	virtual void GetAssetRegistryTags(FAssetRegistryTagsContext Context) const override;

protected:
	virtual bool SupportsMacros() const override
	{
		return false;
	}
	virtual bool SupportsEventGraphs() const override
	{
		return false;
	}
	virtual bool SupportsDelegates() const override
	{
		return false;
	}
	virtual bool SupportsAnimLayers() const override
	{
		return false;
	}
};
