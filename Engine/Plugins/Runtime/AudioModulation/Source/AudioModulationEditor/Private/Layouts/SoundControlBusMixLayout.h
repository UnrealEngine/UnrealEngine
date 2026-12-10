// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "IDetailCustomization.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class USoundControlBusMix;

// Adds a mix's Solo & Mute toggles, and deactivates its editor button activations once no details panel shows the mix.
class FSoundControlBusMixLayoutCustomization final : public IDetailCustomization
{
public:
	static TSharedRef<IDetailCustomization> MakeInstance()
	{
		return MakeShared<FSoundControlBusMixLayoutCustomization>();
	}

	virtual ~FSoundControlBusMixLayoutCustomization() override;

	//~ Begin IDetailCustomization
	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override;
	//~ End IDetailCustomization

private:
	TArray<TWeakObjectPtr<USoundControlBusMix>> CustomizedMixes;
};
