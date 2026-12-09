// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ModularSpec.h"
#include "MTFNativeTestSelfTests.generated.h"

#if WITH_TESTS

UCLASS()
class UMTFNativeTestIndex_Spec : public UModularSpec
{
	GENERATED_BODY()
public:
	virtual void Define() override;
};

// Drives hosts directly inside its Its, so it cannot itself be a hosted test: the engine refuses to begin a hosted test while one is current.
UCLASS()
class UMTFNativeTestHost_Spec : public UModularSpec
{
	GENERATED_BODY()
public:
	virtual void Define() override;
};

UCLASS()
class UMTFNativeDiscovery_Spec : public UModularSpec
{
	GENERATED_BODY()
public:
	virtual void Define() override;
};

UCLASS()
class UMTFNativeRun_Spec : public UModularSpec
{
	GENERATED_BODY()
public:
	virtual void Define() override;
};

#endif
