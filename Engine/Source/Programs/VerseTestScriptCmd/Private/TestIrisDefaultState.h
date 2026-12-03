// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "VerseTestScriptCmd.iris_default_state_base.gen.h"
#include "VerseTestScriptCmd.iris_default_state_native_control.gen.h"

class FLifetimeProperty;

namespace verse
{
namespace VerseTestScriptCmd
{
void ReportNativeAssertionFailure(const TCHAR* Message);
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
