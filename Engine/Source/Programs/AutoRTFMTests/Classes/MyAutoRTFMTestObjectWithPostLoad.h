// Copyright Epic Games, Inc. All Rights Reserved.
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
