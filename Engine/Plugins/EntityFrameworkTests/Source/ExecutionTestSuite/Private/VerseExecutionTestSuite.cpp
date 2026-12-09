// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "VerseExecutionTestSuite.h"
#include "ExecutionTestSuite.test_phase_user.gen.ipp"
#include "ExecutionTestSuite.test_phases.gen.ipp"
#if 0
#include "ExecutionTestSuite.phase_connect_test.gen.ipp"
#include "ExecutionTestSuite.phase_holder_test.gen.ipp"
#endif

namespace verse
{
	int64 test_phase_user::CurrentExecuteCounter = 0;
	int64 test_phase_user::CurrentEventCounter = 0;

	void test_phase_user::CountNextExecute()
	{
		ExecuteCounter = ++CurrentExecuteCounter;
	}

	void test_phase_user::CountNextEvent()
	{
		EventCounter = ++CurrentEventCounter;
	}

	void test_phase_user::CountNextPredictsExecute()
	{
		PredictsExecuteCounter = PredictsExecuteCounter.Get() + 1;
	}

	void test_phase_user::ResetCounter()
	{
		CurrentExecuteCounter = 0;
		CurrentEventCounter = 0;
	}
};