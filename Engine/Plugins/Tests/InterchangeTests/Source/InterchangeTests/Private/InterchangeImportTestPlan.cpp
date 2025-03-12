// Copyright Epic Games, Inc. All Rights Reserved.

#include "InterchangeImportTestPlan.h"
#include "JsonObjectConverter.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Logging/MessageLog.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InterchangeImportTestPlan)

#define LOCTEXT_NAMESPACE "InterchangeImportTestPlan"


bool UInterchangeImportTestPlan::ReadFromJson(const FString& Filename)
{
	FString JsonString;
	if (!FFileHelper::LoadFileToString(JsonString, *Filename))
	{
		return false;
	}

	TSharedPtr<FJsonObject> JsonObject;
	TSharedRef<TJsonReader<>> JsonReader = TJsonReaderFactory<>::Create(JsonString);
	if (!FJsonSerializer::Deserialize(JsonReader, JsonObject) || !JsonObject.IsValid())
	{
		return false;
	}

	if (!FJsonObjectConverter::JsonObjectToUStruct(JsonObject.ToSharedRef(), UInterchangeImportTestPlan::StaticClass(), this))
	{
		return false;
	}

	return true;
}


void UInterchangeImportTestPlan::WriteToJson(const FString& Filename)
{
	FString JsonString;
	if (!FJsonObjectConverter::UStructToJsonObjectString(UInterchangeImportTestPlan::StaticClass(), this, JsonString))
	{
		return;
	}

	FFileHelper::SaveStringToFile(JsonString, *Filename);
}


void UInterchangeImportTestPlan::RunThisTest()
{
	bRunSynchronously = true;
	FMessageLog AutomationEditorLog("AutomationTestingLog");
	FString NewPageName = FString::Printf(TEXT("----- Interchange Import Test: %s----"), *GetPathName());
	FText NewPageNameText = FText::FromString(*NewPageName);
	AutomationEditorLog.Open();
	AutomationEditorLog.NewPage(NewPageNameText);
	AutomationEditorLog.Info(NewPageNameText);

	FAutomationTestFramework& TestFramework = FAutomationTestFramework::Get();
	
	TestFramework.StartTestByName(FString(TEXT("FInterchangeImportTest ")) + GetPathName(), 0);

	FAutomationTestExecutionInfo ExecutionInfo;
	if (TestFramework.StopTest(ExecutionInfo))
	{
		AutomationEditorLog.Info(LOCTEXT("TestPassed", "Passed"));
	}
	else
	{
		for (const auto& Entry : ExecutionInfo.GetEntries())
		{
			switch (Entry.Event.Type)
			{
			case EAutomationEventType::Error:
				AutomationEditorLog.Error(FText::FromString(Entry.ToString()));
				break;

			case EAutomationEventType::Warning:
				AutomationEditorLog.Warning(FText::FromString(Entry.ToString()));
				break;

			case EAutomationEventType::Info:
				AutomationEditorLog.Info(FText::FromString(Entry.ToString()));
				break;
			}
		}
	}

	bRunSynchronously = false;
}

bool UInterchangeImportTestPlan::IsRunningSynchornously() const
{
	return bRunSynchronously;
}

namespace UE::Interchange
{
	FString FInterchangeImportTestPlanStaticHelpers::GetTestNameFromObjectPathString(const FString& InObjectPathString, bool bAddBeautifiedTestNamePrefix /*= false*/)
	{
		FString PackagePath, ObjectName;
		InObjectPathString.Split(TEXT("."), &PackagePath, &ObjectName);

		FString BeautifiedName = PackagePath;
		FPaths::MakePathRelativeTo(BeautifiedName, *GetInterchangeImportTestRootGameFolder());
		BeautifiedName.ReplaceCharInline(TEXT('/'), TEXT('.'));
		BeautifiedName.ReplaceCharInline(TEXT('\\'), TEXT('.'));
		
		if (bAddBeautifiedTestNamePrefix)
		{
			return FString::Printf(TEXT("%s.%s"), *GetBeautifiedTestName() , *BeautifiedName);
		}

		return BeautifiedName;
	}

	FString FInterchangeImportTestPlanStaticHelpers::GetBeautifiedTestName()
	{
		return TEXT("Editor.Interchange");
	}

	FString FInterchangeImportTestPlanStaticHelpers::GetInterchangeImportTestRootGameFolder()
	{
		return TEXT("/Game/Tests/Interchange/");
	}

}
#undef LOCTEXT_NAMESPACE
