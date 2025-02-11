// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "LiveLinkDevice.h"
#include "LiveLinkDeviceCapability.h"
#include "LiveLinkDeviceTests.generated.h"


UINTERFACE()
class LIVELINKDEVICE_API ULiveLinkDeviceCapability_BaseTest : public ULiveLinkDeviceCapability
{
	GENERATED_BODY()
};


class LIVELINKDEVICE_API ILiveLinkDeviceCapability_BaseTest : public ILiveLinkDeviceCapability
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Testing")
	int32 GetValue() const;
	virtual int32 GetValue_Implementation() const PURE_VIRTUAL(ILiveLinkDeviceCapability_BaseTest::GetValue_Implementation, return 0;);

	UFUNCTION(BlueprintCallable, BlueprintNativeEvent, Category="Live Link Device|Testing")
	void SetValue(int32 InValue);
	virtual void SetValue_Implementation(int32 InValue) PURE_VIRTUAL(ILiveLinkDeviceCapability_BaseTest::SetValue_Implementation, );
};

UCLASS()
class ULiveLinkDeviceSettings_BaseTest : public ULiveLinkDeviceSettings
{
	GENERATED_BODY()
};

UCLASS()
class ULiveLinkDevice_BaseTest : public ULiveLinkDevice
	, public ILiveLinkDeviceCapability_BaseTest
{
	GENERATED_BODY()

public:
	virtual TSubclassOf<ULiveLinkDeviceSettings> StaticGetSettingsClass() const { return ULiveLinkDeviceSettings_BaseTest::StaticClass(); }
	//~ Begin ULiveLinkDevice interface
	virtual FText GetDisplayName() const override { return FText::FromString("Test Device"); }
	virtual EDeviceHealth GetDeviceHealth() const override { return EDeviceHealth::Nominal; }
	virtual FText GetHealthText() const override { return FText::FromString("Test Health"); }
	//~ End ULiveLinkDevice interface

	//~ Begin ILiveLinkDeviceCapability_BaseTest interface
	virtual int32 GetValue_Implementation() const override { return TestValue; }
	virtual void SetValue_Implementation(int32 InValue) override { TestValue = InValue; }
	//~ End ILiveLinkDeviceCapability_BaseTest interface

protected:
	int32 TestValue;
};
