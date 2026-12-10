// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ASDPublishPlan.h"

#include "ASDPSDBManifest.h"
#include "Utils/ASDToolUtil.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace ASDTool
{

const TCHAR* PublishActionToString(EASDPublishAction Action)
{
	switch (Action)
	{
		case EASDPublishAction::Initial:
			return TEXT("Initial");
		case EASDPublishAction::NoOp:
			return TEXT("NoOp");
		case EASDPublishAction::Update:
			return TEXT("Update");
		case EASDPublishAction::Replace:
			return TEXT("Replace");
		default:
			checkNoEntry();
			return TEXT("Unknown");
	}
}

bool TryParsePublishAction(const TCHAR* Text, EASDPublishAction& OutAction)
{
	const EASDPublishAction Actions[] =
	{
		EASDPublishAction::Initial,
		EASDPublishAction::NoOp,
		EASDPublishAction::Update,
		EASDPublishAction::Replace,
	};
	for (const EASDPublishAction Action : Actions)
	{
		if (FCString::Strcmp(Text, PublishActionToString(Action)) == 0)
		{
			OutAction = Action;
			return true;
		}
	}
	return false;
}

bool WriteASDPublishPlan(const FString& FilePath, const FASDPublishPlan& Plan, FString& OutError)
{
	const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetNumberField(TEXT("schemaVersion"), ASDPublishPlanVersion);
	Root->SetStringField(TEXT("action"), PublishActionToString(Plan.Action));
	Root->SetStringField(TEXT("baselineDigest"), LexToString(Plan.BaselineDigest));
	Root->SetStringField(TEXT("sodbId"), LexToString(Plan.SODBId));

	TArray<TSharedPtr<FJsonValue>> GroupValues;
	GroupValues.Reserve(Plan.Groups.Num());
	for (const FASDPublishPlanGroup& Group : Plan.Groups)
	{
		const TSharedRef<FJsonObject> GroupObject = MakeShared<FJsonObject>();
		GroupObject->SetStringField(TEXT("adapterFamily"), Group.AdapterFamily);
		GroupObject->SetStringField(TEXT("abi"), LexToString(Group.ABI));
		GroupObject->SetStringField(TEXT("compileInputsId"), LexToString(Group.CompileInputsId));
		GroupObject->SetStringField(TEXT("compilerVersion"), Group.CompilerVersion);

		TArray<TSharedPtr<FJsonValue>> OutputValues;
		for (const FString& Output : Group.ExpectedOutputs)
		{
			OutputValues.Add(MakeShared<FJsonValueString>(Output));
		}
		GroupObject->SetArrayField(TEXT("expectedOutputs"), OutputValues);
		GroupValues.Add(MakeShared<FJsonValueObject>(GroupObject));
	}
	Root->SetArrayField(TEXT("groups"), GroupValues);

	FString Json;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Json);
	FJsonSerializer::Serialize(Root, Writer);
	if (!FFileHelper::SaveStringToFile(Json, *FilePath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		OutError = FString::Printf(TEXT("Failed to write publish plan to '%s'"), *FilePath);
		return false;
	}
	return true;
}

bool ReadASDPublishPlan(const FString& FilePath, FASDPublishPlan& OutPlan, FString& OutError)
{
	OutPlan = FASDPublishPlan();

	FString Json;
	if (!FFileHelper::LoadFileToString(Json, *FilePath))
	{
		OutError = FString::Printf(TEXT("Failed to read publish plan '%s'"), *FilePath);
		return false;
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("Failed to parse publish plan '%s'"), *FilePath);
		return false;
	}

	// Typed and exact: TryGetNumberField alone would round 1.4 and accept the string "1".
	double SchemaVersion = 0.0;
	if (!Root->HasTypedField<EJson::Number>(TEXT("schemaVersion"))
		|| !Root->TryGetNumberField(TEXT("schemaVersion"), SchemaVersion)
		|| SchemaVersion != static_cast<double>(ASDPublishPlanVersion))
	{
		OutError = FString::Printf(TEXT("Publish plan '%s' has schema version %g, expected %d"),
			*FilePath, SchemaVersion, ASDPublishPlanVersion);
		return false;
	}

	FString ActionString;
	if (!Root->TryGetStringField(TEXT("action"), ActionString) || !TryParsePublishAction(*ActionString, OutPlan.Action))
	{
		OutError = FString::Printf(TEXT("Publish plan '%s' has a missing or unknown action '%s'"), *FilePath, *ActionString);
		return false;
	}

	if (!TryReadJsonHash(Root, TEXT("baselineDigest"), OutPlan.BaselineDigest)
		|| !TryReadJsonHash(Root, TEXT("sodbId"), OutPlan.SODBId) || OutPlan.SODBId.IsZero())
	{
		OutError = FString::Printf(TEXT("Publish plan '%s' has a missing or malformed baselineDigest or sodbId"), *FilePath);
		return false;
	}

	const bool bNeedsBaseline = OutPlan.Action != EASDPublishAction::Initial;
	if (bNeedsBaseline == OutPlan.BaselineDigest.IsZero())
	{
		OutError = FString::Printf(TEXT("Publish plan '%s': action %s %s a baseline digest"),
			*FilePath, *ActionString, bNeedsBaseline ? TEXT("requires") : TEXT("must not have"));
		return false;
	}

	const TArray<TSharedPtr<FJsonValue>>* GroupValues = nullptr;
	if (!Root->TryGetArrayField(TEXT("groups"), GroupValues))
	{
		OutError = FString::Printf(TEXT("Publish plan '%s' has no groups array"), *FilePath);
		return false;
	}

	TSet<ASDCore::FASDPSDBGroupKey> GroupKeys;
	for (int32 GroupIndex = 0; GroupIndex < GroupValues->Num(); ++GroupIndex)
	{
		const TSharedPtr<FJsonObject>* GroupObject = nullptr;
		if (!(*GroupValues)[GroupIndex].IsValid() || !(*GroupValues)[GroupIndex]->TryGetObject(GroupObject)
			|| GroupObject == nullptr || !GroupObject->IsValid())
		{
			OutError = FString::Printf(TEXT("Publish plan '%s': group %d is not an object"), *FilePath, GroupIndex);
			return false;
		}

		FASDPublishPlanGroup& Group = OutPlan.Groups.AddDefaulted_GetRef();
		const TArray<TSharedPtr<FJsonValue>>* OutputValues = nullptr;
		if (!(*GroupObject)->TryGetStringField(TEXT("adapterFamily"), Group.AdapterFamily) || Group.AdapterFamily.IsEmpty()
			|| !TryReadJsonUInt64(*GroupObject, TEXT("abi"), Group.ABI) || Group.ABI == 0
			|| !TryReadJsonHash(*GroupObject, TEXT("compileInputsId"), Group.CompileInputsId) || Group.CompileInputsId.IsZero()
			|| !(*GroupObject)->TryGetStringField(TEXT("compilerVersion"), Group.CompilerVersion)
			|| !(*GroupObject)->TryGetArrayField(TEXT("expectedOutputs"), OutputValues) || OutputValues->IsEmpty())
		{
			OutError = FString::Printf(TEXT("Publish plan '%s': group %d has missing or invalid fields"), *FilePath, GroupIndex);
			return false;
		}

		bool bDuplicateGroup = false;
		GroupKeys.Add(ASDCore::FASDPSDBGroupKey(Group.AdapterFamily, Group.ABI), &bDuplicateGroup);
		if (bDuplicateGroup)
		{
			OutError = FString::Printf(TEXT("Publish plan '%s': duplicate group %s / %llu"), *FilePath, *Group.AdapterFamily, Group.ABI);
			return false;
		}

		TSet<FString> OutputNames;
		for (const TSharedPtr<FJsonValue>& OutputValue : *OutputValues)
		{
			FString Output;
			if (!OutputValue.IsValid() || !OutputValue->TryGetString(Output)
				|| !ASDCore::IsSafePSDBManifestPath(Output) || Output.Contains(TEXT("/")) || Output.Contains(TEXT("\\")))
			{
				OutError = FString::Printf(TEXT("Publish plan '%s': group %d has an invalid expected output"), *FilePath, GroupIndex);
				return false;
			}
			bool bDuplicateOutput = false;
			OutputNames.Add(Output, &bDuplicateOutput);
			if (bDuplicateOutput)
			{
				OutError = FString::Printf(TEXT("Publish plan '%s': group %d has duplicate expected output '%s'"), *FilePath, GroupIndex, *Output);
				return false;
			}
			Group.ExpectedOutputs.Add(MoveTemp(Output));
		}
	}

	if ((OutPlan.Action == EASDPublishAction::NoOp) != OutPlan.Groups.IsEmpty())
	{
		OutError = FString::Printf(TEXT("Publish plan '%s': action %s is inconsistent with %d group(s)"),
			*FilePath, *ActionString, OutPlan.Groups.Num());
		return false;
	}

	return true;
}

} // namespace ASDTool
