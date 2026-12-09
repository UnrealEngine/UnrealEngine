// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SubsonicParameterNodeCustomizationBase.h"
#include "Templates/SharedPointer.h"

class IDetailCustomization;

namespace UE::Subsonic::Editor
{
	// Details-panel customization for UK2Node_SetSubsonicExecutorParameters. The parameter surface is
	// collection-level, so the shared layout is used as-is: there is no event to select.
	class FK2Node_SetSubsonicExecutorParametersCustomization : public FSubsonicParameterNodeCustomizationBase
	{
	public:
		static TSharedRef<IDetailCustomization> MakeInstance();
	};
} // namespace UE::Subsonic::Editor
