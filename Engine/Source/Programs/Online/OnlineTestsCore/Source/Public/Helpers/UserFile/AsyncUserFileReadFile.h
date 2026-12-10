// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Online/UserFile.h"
#include "AsyncTestStep.h"

class FAsyncUserFileReadFile : public FAsyncTestStep
{
public:
	using OpType = UE::Online::FUserFileReadFile;
	using OpParamsType = OpType::Params;
	using OpResultType = OpType::Result;
	using OnlineResultType = UE::Online::TOnlineResult<OpType>;

	FAsyncUserFileReadFile(OpParamsType&& InParams)
		: Params(MoveTemp(InParams))
		, ExpectedResult(OpResultType())
	{
	}

	template <typename ResultParam>
	FAsyncUserFileReadFile(OpParamsType&& InParams, ResultParam&& InExpectedResult)
		: Params(MoveTemp(InParams))
		, ExpectedResult(MoveTemp(InExpectedResult))
	{
	}

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		REQUIRE(Services != nullptr);
		UE::Online::IUserFilePtr UserFile = Services->GetUserFileInterface();
		REQUIRE(UserFile != nullptr);
		UE::Online::TOnlineAsyncOpHandle<OpType> Op = UserFile->ReadFile(MoveTemp(Params));

		Op.OnComplete([this, Promise](const OnlineResultType Result) mutable
		{
			// CHECK, not REQUIRE: this runs inside the implementation's TFuture continuations, and a failed REQUIRE would
			// throw through them and abort the process. A false result ends the test in FAsyncTestStep::Tick instead.
			CAPTURE(Result);
			bool bResultAsExpected = Result.IsOk() == ExpectedResult.IsOk();
			CHECK(bResultAsExpected);
			if (bResultAsExpected && Result.IsOk())
			{
				bResultAsExpected = *Result.GetOkValue().FileContents == *ExpectedResult.GetOkValue().FileContents;
				CHECK(bResultAsExpected);
			}
			else if (bResultAsExpected)
			{
				bResultAsExpected = Result.GetErrorValue() == ExpectedResult.GetErrorValue();
				CHECK(bResultAsExpected);
			}

			Promise->SetValue(bResultAsExpected);
		});
	}

protected:
	OpParamsType Params;
	OnlineResultType ExpectedResult;
};