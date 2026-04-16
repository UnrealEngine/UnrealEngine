// Copyright Epic Games, Inc. All Rights Reserved.

#include "ModelContextProtocolDeferredToolLoader.h"

#include "Dom/JsonObject.h"
#include "ModelContextProtocol.h"
#include "ModelContextProtocolToolResults.h"

namespace
{
	TSharedPtr<FJsonObject> MakeToolsetNameSchema(const FString& Description)
	{
		TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
		Schema->SetStringField(TEXT("type"), TEXT("object"));

		TSharedPtr<FJsonObject> Properties = MakeShared<FJsonObject>();
		TSharedPtr<FJsonObject> ToolsetNameProp = MakeShared<FJsonObject>();
		ToolsetNameProp->SetStringField(TEXT("type"), TEXT("string"));
		ToolsetNameProp->SetStringField(TEXT("description"), Description);
		Properties->SetObjectField(TEXT("toolset_name"), ToolsetNameProp);
		Schema->SetObjectField(TEXT("properties"), Properties);

		TArray<TSharedPtr<FJsonValue>> RequiredArray;
		RequiredArray.Add(MakeShared<FJsonValueString>(TEXT("toolset_name")));
		Schema->SetArrayField(TEXT("required"), RequiredArray);

		return Schema;
	}
}

// -- FListToolsetsTool --

FListToolsetsTool::FListToolsetsTool(FListToolsetsDelegate InDelegate)
	: ListDelegate(MoveTemp(InDelegate))
{
}

TSharedPtr<FJsonObject> FListToolsetsTool::GetInputJsonSchema() const
{
	TSharedPtr<FJsonObject> Schema = MakeShared<FJsonObject>();
	Schema->SetStringField(TEXT("type"), TEXT("object"));
	Schema->SetObjectField(TEXT("properties"), MakeShared<FJsonObject>());
	return Schema;
}

FModelContextProtocolToolResult FListToolsetsTool::Run(const TSharedPtr<FJsonObject>& Params)
{
	FString Result = ListDelegate();
	return UE::ModelContextProtocol::MakeTextResult(Result);
}

// -- FDescribeToolsetTool --

FDescribeToolsetTool::FDescribeToolsetTool(FDescribeToolsetDelegate InDelegate)
	: DescribeDelegate(MoveTemp(InDelegate))
{
}

TSharedPtr<FJsonObject> FDescribeToolsetTool::GetInputJsonSchema() const
{
	return MakeToolsetNameSchema(TEXT("Name of the toolset to describe. Use list_toolsets to see available names."));
}

FModelContextProtocolToolResult FDescribeToolsetTool::Run(const TSharedPtr<FJsonObject>& Params)
{
	if (!Params.IsValid())
	{
		return UE::ModelContextProtocol::MakeErrorResult(TEXT("Missing parameters."));
	}

	FString ToolsetName;
	if (!Params->TryGetStringField(TEXT("toolset_name"), ToolsetName) || ToolsetName.IsEmpty())
	{
		return UE::ModelContextProtocol::MakeErrorResult(TEXT("Missing required parameter: toolset_name"));
	}

	TValueOrError<FString, FString> Result = DescribeDelegate(ToolsetName);
	if (Result.HasError())
	{
		return UE::ModelContextProtocol::MakeErrorResult(Result.GetError());
	}

	return UE::ModelContextProtocol::MakeTextResult(Result.GetValue());
}

// -- FLoadToolsetTool --

FLoadToolsetTool::FLoadToolsetTool(FLoadToolsetDelegate InDelegate)
	: LoadDelegate(MoveTemp(InDelegate))
{
}

TSharedPtr<FJsonObject> FLoadToolsetTool::GetInputJsonSchema() const
{
	return MakeToolsetNameSchema(TEXT("Name of the toolset to load. Use list_toolsets to see available names."));
}

FModelContextProtocolToolResult FLoadToolsetTool::Run(const TSharedPtr<FJsonObject>& Params)
{
	if (!Params.IsValid())
	{
		return UE::ModelContextProtocol::MakeErrorResult(TEXT("Missing parameters."));
	}

	FString ToolsetName;
	if (!Params->TryGetStringField(TEXT("toolset_name"), ToolsetName) || ToolsetName.IsEmpty())
	{
		return UE::ModelContextProtocol::MakeErrorResult(TEXT("Missing required parameter: toolset_name"));
	}

	FString ResultText;
	bool bSuccess = LoadDelegate(ToolsetName, ResultText);
	if (!bSuccess)
	{
		return UE::ModelContextProtocol::MakeErrorResult(ResultText);
	}

	return UE::ModelContextProtocol::MakeTextResult(ResultText);
}
