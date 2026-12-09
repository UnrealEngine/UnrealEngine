// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "K2Node_SetSubsonicExecutorParametersCustomization.h"

#include "IDetailCustomization.h"


namespace UE::Subsonic::Editor
{
	TSharedRef<IDetailCustomization> FK2Node_SetSubsonicExecutorParametersCustomization::MakeInstance()
	{
		return MakeShared<FK2Node_SetSubsonicExecutorParametersCustomization>();
	}
} // namespace UE::Subsonic::Editor
