// Copyright Epic Games, Inc. All Rights Reserved.

#include "K2Node_SetSubsonicExecutorParametersCustomization.h"

#include "IDetailCustomization.h"


namespace UE::Subsonic::Editor
{
	TSharedRef<IDetailCustomization> FK2Node_SetSubsonicExecutorParametersCustomization::MakeInstance()
	{
		return MakeShared<FK2Node_SetSubsonicExecutorParametersCustomization>();
	}
} // namespace UE::Subsonic::Editor
