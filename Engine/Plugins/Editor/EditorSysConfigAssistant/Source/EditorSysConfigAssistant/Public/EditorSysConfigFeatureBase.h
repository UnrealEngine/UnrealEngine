// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "EditorSysConfigFeature.h"
#include "Internationalization/Text.h"
#include "Misc/AssertionMacros.h"

#define UE_API EDITORSYSCONFIGASSISTANT_API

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

	/** Defaults to failures only. Override to also fix a Warning. */
	virtual bool IsCurrentStatusFixable() const override
	{
		return GetStatus() == EEditorSysConfigStatus::Fail;
	}

	virtual bool SupportsIgnoring() const override
	{
		return true;
	}

	/**
	 * The base implementation stores the feature's version GUID in GEditorSettingsIni, and reports nothing ignored
	 * when SupportsIgnoring() is false. A feature can override these methods to bind its ignored state to another source.
	 */
	UE_API virtual bool IsFeatureIgnored() const override;
	UE_API virtual void IgnoreFeature() override;
	UE_API virtual void RestoreIgnoredFeature() override;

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

#undef UE_API
