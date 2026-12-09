// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "VerseExecution.h"

#include "ExecutionTestSuite.test_phase_user.gen.h"
#include "ExecutionTestSuite.test_phases.gen.h"

namespace verse
{
	class test_phase_user : public UObject
	{
		TEST_PHASE_USER_BODY()

		static int64 CurrentExecuteCounter;
		static int64 CurrentEventCounter;

	public:

		TPtr<int64> ExecuteCounter;
		TPtr<double> ExecuteTime;
		TPtr<int64> EventCounter;
		TPtr<double> EventTime;
		TPtr<int64> Counter2;
		TPtr<int64> PredictsExecuteCounter;
		void CountNextExecute();
		void CountNextEvent();
		void CountNextPredictsExecute();
		static void ResetCounter();
	};

	class test_phases : public UObject
	{
		TEST_PHASES_BODY()

	public:
	};

};





#if 0 
#include "ExecutionTestSuite.phase_connect_test.gen.h"
#include "ExecutionTestSuite.phase_holder_test.gen.h"

namespace verse
{
	class phase_connect_test : public UObject	 
	{
		PHASE_CONNECT_TEST_BODY()		

		public:

			TPtr<int64> Counter;
			
	};

	class phase_holder_test : public UObject
	{
		PHASE_HOLDER_TEST_BODY()

		public:
	};

};

#endif
