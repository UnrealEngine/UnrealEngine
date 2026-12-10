// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "MyAutoRTFMTestObjectWithPostLoad.generated.h"

UCLASS()
class UMyAutoRTFMTestObjectWithPostLoad : public UObject
{
	GENERATED_BODY()

public:
	using FPostLoadCallback = void(UMyAutoRTFMTestObjectWithPostLoad&);

	UMyAutoRTFMTestObjectWithPostLoad(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	int Value = 42;

	static FPostLoadCallback* PostLoadCallback;

	void PostLoad() override;
};
