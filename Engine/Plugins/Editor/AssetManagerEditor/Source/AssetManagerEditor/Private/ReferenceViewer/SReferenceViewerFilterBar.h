// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Filters/SFilterBar.h"

struct FReferenceNodeInfo;
class UReferenceViewerSettings;

class SReferenceViewerFilterBar : public SFilterBar< FReferenceNodeInfo& > 
{

public:

	/** Constructs this widget with InArgs and InSettings. */
	void Construct( const FArguments& InArgs, UReferenceViewerSettings* InSettings );

	/** Saves any settings to config that should be persistent between editor sessions */
	void SaveSettings() override;

	/** Loads any settings to config that should be persistent between editor sessions */
	void LoadSettings() override;

private:
	TWeakObjectPtr<UReferenceViewerSettings> Settings;

};
