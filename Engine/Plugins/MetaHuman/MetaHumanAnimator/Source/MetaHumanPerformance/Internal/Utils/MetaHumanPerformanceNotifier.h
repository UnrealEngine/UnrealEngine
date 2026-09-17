// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"
#include "FrameRange.h"

class UMetaHumanPerformance;

#define UE_API METAHUMANPERFORMANCE_API

class FMetaHumanPerformanceNotifier : public TSharedFromThis<FMetaHumanPerformanceNotifier>
{
private:
	
	struct FPrivateToken { explicit FPrivateToken() = default; };

public:

	static UE_API TSharedRef<FMetaHumanPerformanceNotifier> Attach(UMetaHumanPerformance* InPerformance);

	explicit FMetaHumanPerformanceNotifier(UMetaHumanPerformance* InPerformance, FPrivateToken);
	UE_API ~FMetaHumanPerformanceNotifier();

	FMetaHumanPerformanceNotifier(const FMetaHumanPerformanceNotifier&) = delete;
	FMetaHumanPerformanceNotifier& operator=(const FMetaHumanPerformanceNotifier&) = delete;

	UE_API void AttachButton(const FText& InButtonName, FSimpleDelegate InButtonDelegate);
	UE_API void StartShowing();

private:

	class FImpl;
	TPimplPtr<FImpl> Impl;
};

#undef UE_API
