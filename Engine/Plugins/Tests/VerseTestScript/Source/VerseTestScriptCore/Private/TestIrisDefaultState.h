// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM.h"
#include "VerseTestScriptCmd.iris_default_state_base.gen.h"
#include "VerseTestScriptCmd.iris_default_state_native_control.gen.h"

class FLifetimeProperty;

namespace verse
{
namespace VerseTestScriptCmd
{
AUTORTFM_DISABLE void ReportNativeAssertionFailure(const TCHAR* Message);
}

class iris_default_state_base : public UObject
{
	IRIS_DEFAULT_STATE_BASE_BODY();

public:
	TVal<int64> Tag;

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
};

class iris_default_state_native_control : public iris_default_state_base
{
	IRIS_DEFAULT_STATE_NATIVE_CONTROL_BODY();

public:
	iris_default_state_native_control();

	TVal<double> NativeValue;
};
}
