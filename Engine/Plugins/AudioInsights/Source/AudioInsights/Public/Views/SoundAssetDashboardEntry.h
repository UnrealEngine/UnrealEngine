// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AudioDefines.h"
#include "Containers/UnrealString.h"
#include "HAL/Platform.h"
#include "Math/NumericLimits.h"
#include "Misc/CoreMiscDefines.h"
#include "AudioInsightsDataSource.h"

class FText;
class UObject;

#define UE_API AUDIOINSIGHTS_API

namespace UE::Audio::Insights
{
	class IObjectDashboardEntry : public IDashboardDataViewEntry
	{
	public:
		virtual ~IObjectDashboardEntry() = default;

		virtual FText GetDisplayName() const = 0;
		virtual FString GetObjectPath() const { return FString(); }
		virtual const UObject* GetObject() const = 0;
		virtual UObject* GetObject() = 0;
	};

	struct FSoundAssetDashboardEntry : public IObjectDashboardEntry
	{
		virtual ~FSoundAssetDashboardEntry() = default;

		UE_API virtual FText GetDisplayName() const override;
		virtual FString GetObjectPath() const override { return Name; }
		UE_API virtual const UObject* GetObject() const override;
		UE_API virtual UObject* GetObject() override;
		UE_API virtual bool IsValid() const override;

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 PlayOrder = INDEX_NONE;
		uint64 ComponentId = TNumericLimits<uint64>::Max();
		double Timestamp = 0.0;
		FString Name;
	};
}

#undef UE_API
