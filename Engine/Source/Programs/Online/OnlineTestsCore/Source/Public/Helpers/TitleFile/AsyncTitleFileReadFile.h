// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Online/OnlineAsyncOpHandle.h"
#include "Online/TitleFile.h"
#include "AsyncTestStep.h"

class FAsyncTitleFileReadFile : public FAsyncTestStep
{
public:
	using ParamsType = UE::Online::FTitleFileReadFile::Params;
	using ResultType = UE::Online::TOnlineResult<UE::Online::FTitleFileReadFile>;

	template <typename ResultParam>
	FAsyncTitleFileReadFile(ParamsType&& InParams, ResultParam&& InExpectedResult)
		: Params(MoveTemp(InParams))
		, ExpectedResult(MoveTemp(InExpectedResult))
	{
	}

	virtual void Run(FAsyncStepResult Promise, const IOnlineServicesPtr& Services) override
	{
		REQUIRE(Services != nullptr);
		UE::Online::ITitleFilePtr TitleFile = Services->GetTitleFileInterface();
		REQUIRE(TitleFile != nullptr);
		UE::Online::TOnlineAsyncOpHandle<UE::Online::FTitleFileReadFile> Op = TitleFile->ReadFile(MoveTemp(Params));
		Op.OnComplete([this, Promise](const ResultType Result) mutable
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
	ParamsType Params;
	ResultType ExpectedResult;
};