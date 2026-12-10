// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Online/Trace/Test/RecordingTraceProvider.h"
#include "Online/Trace/TraceProvider.h"

namespace UE::Online::Trace::Test
{

/**
 * Installs a new FRecordingTraceProvider for its lifetime, then restores the provider that was installed before,
 * re-deciding every scope each time. Use it as a TEST_CASE_METHOD fixture, or on the stack. Create and destroy it
 * while no other thread starts spans; fixtures nest, and nested ones must end in reverse order, else the run stops with a fatal error. Every span
 * it recorded must have ended, and no copy of a handle to one may be used, once it goes.
 */
class FScopedTestTraceProvider
{
public:
	ONLINETRACINGTESTSUPPORT_API FScopedTestTraceProvider();
	ONLINETRACINGTESTSUPPORT_API ~FScopedTestTraceProvider();

	FScopedTestTraceProvider(const FScopedTestTraceProvider&) = delete;
	FScopedTestTraceProvider& operator=(const FScopedTestTraceProvider&) = delete;

	FRecordingTraceProvider& Get()
	{
		return Recorder;
	}

	const FRecordingTraceProvider& Get() const
	{
		return Recorder;
	}

	FRecordingTraceProvider* operator->()
	{
		return &Recorder;
	}

	const FRecordingTraceProvider* operator->() const
	{
		return &Recorder;
	}

private:
	/** Declared before PreviousProvider: the constructor installs it while initializing PreviousProvider. */
	FRecordingTraceProvider Recorder;
	ITraceProvider* PreviousProvider = nullptr;
};

} // UE::Online::Trace::Test
