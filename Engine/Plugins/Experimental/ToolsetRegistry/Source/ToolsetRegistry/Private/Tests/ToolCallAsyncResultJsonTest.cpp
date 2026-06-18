// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dom/JsonValue.h"
#include "Misc/AutomationTest.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "UObject/ObjectPtr.h"

#include "ToolsetRegistry/ToolCallAsyncResultJson.h"
#include "ToolsetRegistry/ToolCallAsyncResultVoid.h"
#include "Tests/ToolCallAsyncResultTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

class AUTORTFM_DISABLE FToolCallAsyncResultJsonSpec :
	public FToolCallAsyncResultBaseSpec
{
public:
	using BaseSpec::BaseSpec;

	virtual void Define() override
	{
		SetupCreateResult<UToolCallAsyncResultJsonTestStub>();
		SetResultValue = [this]()
			{
				return CastChecked<UToolCallAsyncResultJsonTestStub>(Result)->SetValue(
					MakeShared<FJsonValueString>(TEXT("hello")));
			};
		ExpectedJsonValue = MakeShared<FJsonValueString>(TEXT("hello"));
		BaseSpec::Define();
	}

	virtual FString GetBeautifiedTestName() const override
	{
		return TEXT("AIAssistant.ToolsetRegistry.ToolCallAsyncResult.Json");
	}
};

namespace
{
	FToolCallAsyncResultJsonSpec FToolCallAsyncResultJsonSpecInstance(
		TEXT("FToolCallAsyncResultJsonSpec"));
}

#endif  // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
