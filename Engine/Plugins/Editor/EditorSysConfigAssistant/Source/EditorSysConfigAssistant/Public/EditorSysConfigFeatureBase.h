// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "EditorSysConfigFeature.h"
#include "Internationalization/Text.h"
#include "Misc/AssertionMacros.h"


class FEditorSysConfigFeatureBase : public IEditorSysConfigFeature
{
public:
	virtual EEditorSysConfigStatus GetStatus() const override
	{
		return CheckStatus;
	}

	virtual FText GetDisplayValue() const override
	{
		return DisplayValue;
	}

	virtual FText GetStatusDescription() const override
	{
		return StatusDescription;
	}

	virtual FOnEditorSysConfigFeatureChanged& OnChanged() override
	{
		return OnChangedDelegate;
	}

protected:
	void BroadcastOnChanged()
	{
		check(IsInGameThread());
		OnChangedDelegate.Broadcast();
	}

	EEditorSysConfigStatus CheckStatus = EEditorSysConfigStatus::Unknown;
	FText DisplayValue;
	FText StatusDescription;

private:
	FOnEditorSysConfigFeatureChanged OnChangedDelegate;
};
