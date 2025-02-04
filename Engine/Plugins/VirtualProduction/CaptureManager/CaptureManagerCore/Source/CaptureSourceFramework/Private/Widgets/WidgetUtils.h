// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CaptureSourceCapability.h"

#include "Widgets/SWidget.h"

namespace UE::CaptureManager::Private
{

TSharedPtr<SWidget> CreateParamWidget(const FPropertyDesc& InProperty, FPropertyValue& InPropertyValue);
TSharedPtr<SWidget> MakeKeyWidget(const FPropertyDesc& InProperty);
TSharedPtr<SWidget> MakeValueWidget(const FPropertyDesc& InProperty, FPropertyValue& InPropertyValue);
TSharedPtr<SWidget> MakeValueWidget(FCaptureSourceCapability* InCapability, const FPropertyDesc& InProperty, FPropertyValue& InPropertyValue);
FPropertyValue GetDefaultValueForProperty(const FPropertyDesc& InProperty);

}