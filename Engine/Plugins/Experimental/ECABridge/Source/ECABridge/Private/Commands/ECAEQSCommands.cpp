// Copyright Epic Games, Inc. All Rights Reserved.

#include "Commands/ECAEQSCommands.h"
#include "Commands/ECACommand.h"
#include "EnvironmentQuery/EnvQuery.h"
#include "EnvironmentQuery/EnvQueryOption.h"
#include "EnvironmentQuery/EnvQueryGenerator.h"
#include "EnvironmentQuery/EnvQueryTest.h"

// Register the command
REGISTER_ECA_COMMAND(FECACommand_GetEQSInfo)

//------------------------------------------------------------------------------
// Helper: Convert EQS enums to strings
//------------------------------------------------------------------------------

static FString TestPurposeToString(EEnvTestPurpose::Type Purpose)
{
	switch (Purpose)
	{
	case EEnvTestPurpose::Filter:         return TEXT("Filter");
	case EEnvTestPurpose::Score:           return TEXT("Score");
	case EEnvTestPurpose::FilterAndScore:  return TEXT("FilterAndScore");
	default:                               return TEXT("Unknown");
	}
}

static FString FilterTypeToString(EEnvTestFilterType::Type FilterType)
{
	switch (FilterType)
	{
	case EEnvTestFilterType::Minimum:  return TEXT("Minimum");
	case EEnvTestFilterType::Maximum:  return TEXT("Maximum");
	case EEnvTestFilterType::Range:    return TEXT("Range");
	case EEnvTestFilterType::Match:    return TEXT("Match");
	default:                           return TEXT("Unknown");
	}
}

static FString ScoreEquationToString(EEnvTestScoreEquation::Type Equation)
{
	switch (Equation)
	{
	case EEnvTestScoreEquation::Linear:        return TEXT("Linear");
	case EEnvTestScoreEquation::Square:         return TEXT("Square");
	case EEnvTestScoreEquation::InverseLinear:  return TEXT("InverseLinear");
	case EEnvTestScoreEquation::SquareRoot:     return TEXT("SquareRoot");
	case EEnvTestScoreEquation::Constant:       return TEXT("Constant");
	default:                                    return TEXT("Unknown");
	}
}

static FString TestCostToString(EEnvTestCost::Type Cost)
{
	switch (Cost)
	{
	case EEnvTestCost::Low:     return TEXT("Low");
	case EEnvTestCost::Medium:  return TEXT("Medium");
	case EEnvTestCost::High:    return TEXT("High");
	default:                    return TEXT("Unknown");
	}
}

//------------------------------------------------------------------------------
// GetEQSInfo
//------------------------------------------------------------------------------

FECACommandResult FECACommand_GetEQSInfo::Execute(const TSharedPtr<FJsonObject>& Params)
{
	FString AssetPath;
	if (!GetStringParam(Params, TEXT("asset_path"), AssetPath))
	{
		return FECACommandResult::Error(TEXT("Missing required parameter: asset_path"));
	}

	UEnvQuery* Query = LoadObject<UEnvQuery>(nullptr, *AssetPath);
	if (!Query)
	{
		return FECACommandResult::Error(FString::Printf(TEXT("EQS query not found: %s"), *AssetPath));
	}

	TSharedPtr<FJsonObject> Result = MakeResult();
	Result->SetStringField(TEXT("asset_path"), AssetPath);
	Result->SetStringField(TEXT("asset_name"), Query->GetName());
	Result->SetStringField(TEXT("asset_class"), TEXT("EnvQuery"));
	Result->SetStringField(TEXT("query_name"), Query->GetQueryName().ToString());

	// Options (each is a generator + tests)
	const TArray<UEnvQueryOption*>& Options = Query->GetOptions();
	if (Options.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> OptionsArray;
		for (const UEnvQueryOption* Option : Options)
		{
			if (Option)
			{
				OptionsArray.Add(MakeShared<FJsonValueObject>(SerializeOption(Option)));
			}
		}
		Result->SetArrayField(TEXT("options"), OptionsArray);
	}

	return FECACommandResult::Success(Result);
}

//------------------------------------------------------------------------------
// SerializeOption — a generator paired with its tests
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetEQSInfo::SerializeOption(const UEnvQueryOption* Option) const
{
	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();

	if (!Option)
	{
		return Obj;
	}

	// Description
	FText Title = Option->GetDescriptionTitle();
	if (!Title.IsEmpty())
	{
		Obj->SetStringField(TEXT("description_title"), Title.ToString());
	}

	// Generator
	if (Option->Generator)
	{
		Obj->SetObjectField(TEXT("generator"), SerializeGenerator(Option->Generator));
	}

	// Tests
	if (Option->Tests.Num() > 0)
	{
		TArray<TSharedPtr<FJsonValue>> TestsArray;
		for (const UEnvQueryTest* Test : Option->Tests)
		{
			if (Test)
			{
				TestsArray.Add(MakeShared<FJsonValueObject>(SerializeTest(Test)));
			}
		}
		Obj->SetArrayField(TEXT("tests"), TestsArray);
	}

	return Obj;
}

//------------------------------------------------------------------------------
// SerializeGenerator — the item generator for an option
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetEQSInfo::SerializeGenerator(const UEnvQueryGenerator* Generator) const
{
	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();

	if (!Generator)
	{
		return Obj;
	}

	Obj->SetStringField(TEXT("class"), Generator->GetClass()->GetName());

	// Option name (user-facing label)
	if (!Generator->OptionName.IsEmpty())
	{
		Obj->SetStringField(TEXT("option_name"), Generator->OptionName);
	}

	// Item type
	if (Generator->ItemType)
	{
		Obj->SetStringField(TEXT("item_type"), Generator->ItemType->GetName());
	}

	// Human-readable descriptions from the node
	FText Title = Generator->GetDescriptionTitle();
	if (!Title.IsEmpty())
	{
		Obj->SetStringField(TEXT("description_title"), Title.ToString());
	}

	FText Details = Generator->GetDescriptionDetails();
	if (!Details.IsEmpty())
	{
		Obj->SetStringField(TEXT("description_details"), Details.ToString());
	}

	return Obj;
}

//------------------------------------------------------------------------------
// SerializeTest — a filter/scoring test
//------------------------------------------------------------------------------

TSharedPtr<FJsonObject> FECACommand_GetEQSInfo::SerializeTest(const UEnvQueryTest* Test) const
{
	TSharedPtr<FJsonObject> Obj = MakeShared<FJsonObject>();

	if (!Test)
	{
		return Obj;
	}

	Obj->SetStringField(TEXT("class"), Test->GetClass()->GetName());

	// Human-readable descriptions
	FText Title = Test->GetDescriptionTitle();
	if (!Title.IsEmpty())
	{
		Obj->SetStringField(TEXT("description_title"), Title.ToString());
	}

	FText Details = Test->GetDescriptionDetails();
	if (!Details.IsEmpty())
	{
		Obj->SetStringField(TEXT("description_details"), Details.ToString());
	}

	// Test purpose
	Obj->SetStringField(TEXT("test_purpose"), TestPurposeToString(Test->TestPurpose));

	// Test comment
	if (!Test->TestComment.IsEmpty())
	{
		Obj->SetStringField(TEXT("test_comment"), Test->TestComment);
	}

	// Test order
	Obj->SetNumberField(TEXT("test_order"), Test->TestOrder);

	// Cost
	Obj->SetStringField(TEXT("cost"), TestCostToString(Test->Cost));

	// Filter settings (only relevant when filtering)
	if (Test->IsFiltering())
	{
		Obj->SetStringField(TEXT("filter_type"), FilterTypeToString(Test->FilterType));

		if (Test->GetWorkOnFloatValues())
		{
			if (Test->FilterType == EEnvTestFilterType::Minimum || Test->FilterType == EEnvTestFilterType::Range)
			{
				Obj->SetNumberField(TEXT("filter_min"), Test->FloatValueMin.DefaultValue);
			}
			if (Test->FilterType == EEnvTestFilterType::Maximum || Test->FilterType == EEnvTestFilterType::Range)
			{
				Obj->SetNumberField(TEXT("filter_max"), Test->FloatValueMax.DefaultValue);
			}
		}
		else
		{
			Obj->SetBoolField(TEXT("filter_match_value"), Test->BoolValue.DefaultValue);
		}
	}

	// Scoring settings (only relevant when scoring)
	if (Test->IsScoring())
	{
		Obj->SetStringField(TEXT("scoring_equation"), ScoreEquationToString(Test->ScoringEquation));
		Obj->SetNumberField(TEXT("scoring_factor"), Test->ScoringFactor.DefaultValue);
	}

	return Obj;
}
