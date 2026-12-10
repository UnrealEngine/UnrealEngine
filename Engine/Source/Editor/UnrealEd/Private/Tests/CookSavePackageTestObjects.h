// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "CookSavePackageTestObjects.generated.h"

/** Test-only object that declares a load build dependency on GetDependencyPackageName() in its cook event. */
UCLASS(HideDropdown, NotBlueprintable)
class UCookSaveTestDependencyDeclarer : public UObject
{
	GENERATED_BODY()

public:
	virtual void OnCookEvent(UE::Cook::ECookEvent CookEvent, UE::Cook::FCookEventContext& CookContext) override;

	/** A package nothing else references, so the save result only contains it if OnCookEvent ran. */
	static FName GetDependencyPackageName();
};

/** Test-only object that reports whether its Serialize is running on this thread. */
UCLASS(HideDropdown, NotBlueprintable)
class UCookSaveTestSerializeMarker : public UObject
{
	GENERATED_BODY()

public:
	virtual void Serialize(FArchive& Ar) override;

	static bool IsSerializing();
};

/** Test-only object whose PreSave creates a UCookSaveTestDependencyDeclarer in its package. */
UCLASS(HideDropdown, NotBlueprintable)
class UCookSaveTestPreSaveCreator : public UObject
{
	GENERATED_BODY()

public:
	virtual void PreSave(FObjectPreSaveContext SaveContext) override;

	UPROPERTY()
	TObjectPtr<UCookSaveTestDependencyDeclarer> CreatedInPreSave;
};

/** Test-only object whose CollectSaveOverrides marks OmittedBySaveOverride transient in cook saves. */
UCLASS(HideDropdown, NotBlueprintable)
class UCookSaveTestTransientOverride : public UObject
{
	GENERATED_BODY()

public:
	virtual void CollectSaveOverrides(FObjectCollectSaveOverridesContext SaveContext) override;

	UPROPERTY()
	int32 OmittedBySaveOverride = 0;

	UPROPERTY()
	int32 WrittenBySave = 0;
};
