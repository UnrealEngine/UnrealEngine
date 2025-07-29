// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointer.h"

namespace UE::Audio::Insights
{
	using FDataPoint = TPair<double, float>; // (Timestamp, Value)

	class IDashboardDataViewEntry : public TSharedFromThis<IDashboardDataViewEntry>
	{
	public:
		virtual ~IDashboardDataViewEntry() = default;

		virtual bool IsValid() const = 0;
	};

	class IDashboardDataTreeViewEntry : public TSharedFromThis<IDashboardDataTreeViewEntry>
	{
	public:
		virtual ~IDashboardDataTreeViewEntry() = default;

		virtual bool IsValid() const = 0;
		virtual int32 GetEntryID() const = 0;
		virtual const FText& GetDisplayName() const = 0;
		virtual const FLinearColor& GetEntryColor() const = 0;
		virtual bool HasSetInitExpansion() const = 0;
		virtual void ResetHasSetInitExpansion() = 0;

		TArray<TSharedPtr<IDashboardDataTreeViewEntry>> Children;
		bool bIsExpanded = false;
	};

	class IAudioMeterableEntry
	{
	public:
		virtual ~IAudioMeterableEntry() = default;

		virtual int32 GetNumChannels() const = 0;
		virtual const TArray<float>& GetEnvelopeValues() const = 0;
	};
} // namespace UE::Audio::Insights
