// Copyright Epic Games, Inc. All Rights Reserved.

#include "RigMapperProcessor.h"
#include "RigMapperLog.h"
#include "RigMapperDefinition.h"


FRigMapperProcessor::FRigMapperProcessor(const TArray<URigMapperDefinition*>& InDefinitions)
{
	LoadDefinitions(InDefinitions, RigMappers);
	IndexCache.AddDefaulted(RigMappers.Num());
}

FRigMapperProcessor::FRigMapperProcessor(URigMapperDefinition* InDefinition)
{
	LoadDefinitions({ InDefinition }, RigMappers);
	IndexCache.AddDefaulted(RigMappers.Num());
}

FRigMapperProcessor::FRigMapperProcessor(const TArray<TSharedPtr<FacialRigMapping::FRigMapper>>& InRigMappers): RigMappers(InRigMappers)
{
	IndexCache.AddDefaulted(RigMappers.Num());	
}

FRigMapperProcessor::FRigMapperProcessor(TSharedPtr<FacialRigMapping::FRigMapper> InRigMapper): RigMappers( { InRigMapper } )
{
	IndexCache.AddDefaulted();
}

bool FRigMapperProcessor::LoadDefinitions(const TArray<URigMapperDefinition*>& Definitions, TArray<TSharedPtr<FacialRigMapping::FRigMapper>>& RigMappers)
{
	if (Definitions.IsEmpty())
	{
		UE_LOG(LogRigMapper, Error, TEXT("Not enough definitions to remap"))
		return false;
	}
	
	RigMappers.Empty(Definitions.Num());
	
	for (int32 DefinitionIndex = 0; DefinitionIndex < Definitions.Num(); DefinitionIndex++)
	{
		if (!Definitions[DefinitionIndex])
		{
			UE_LOG(LogRigMapper, Error, TEXT("Invalid definition at index: %d"), DefinitionIndex)
			RigMappers.Empty();
			return false;
		}

		// check if the definition is validated ... if not, warn
		if (!Definitions[DefinitionIndex]->WasDefinitionValidated())
		{
			UE_LOG(LogRigMapper, Warning, TEXT("RigMapper definition asset at index %d (%s) was not validated please ensure that all RigMapper node definitions have been set to validated assets."), DefinitionIndex, *Definitions[DefinitionIndex]->GetPathName())
		}
		
		TSharedPtr<FacialRigMapping::FRigMapper> RigMapper = MakeShared<FacialRigMapping::FRigMapper>();
		
		if (!RigMapper->LoadDefinition(Definitions[DefinitionIndex]))
		{
			UE_LOG(LogRigMapper, Error, TEXT("Could not load definition at index %d (%s)"), DefinitionIndex, *Definitions[DefinitionIndex]->GetPathName())
			RigMappers.Empty();
			return false;
		}
		
		RigMappers.Add(RigMapper);
	}
	
	// todo: check definitions chain 
	
	return true;
}

bool FRigMapperProcessor::IsValid() const
{
	if (RigMappers.IsEmpty())
	{
		return false;
	}
	for (int32 RigIndex = 0; RigIndex < RigMappers.Num(); RigIndex++)
	{
		if (!RigMappers[RigIndex])
		{
			return false;
		}
	}
	return true;
}

const TArray<FString>& FRigMapperProcessor::GetInputNames() const
{
	return RigMappers[0]->GetInputNames();
}

const TArray<FString>& FRigMapperProcessor::GetOutputNames() const
{
	return RigMappers.Last()->GetOutputNames();
}

bool FRigMapperProcessor::EvaluateFrames(const TArray<FString>& CurveNames, const TArray<FPoseValues>& InFrameValues, TArray<FPoseValues>& OutFrameValues)
{
	if (!IsValid())
	{
		return false;
	}
	bool bValid = true;
	
	for (int32 RigIndex = 0; RigIndex < RigMappers.Num(); RigIndex++)
	{
		OutFrameValues.Reset(InFrameValues.Num());
		OutFrameValues.AddDefaulted(InFrameValues.Num());
	
		for (int32 FrameIndex = 0; FrameIndex < InFrameValues.Num(); FrameIndex++)
		{
			if (RigIndex == 0)
			{
				bValid &= EvaluateFrame_Internal(CurveNames, InFrameValues[FrameIndex], OutFrameValues[FrameIndex], RigIndex);
			}
			else
			{
				bValid &= EvaluateFrame_Internal(RigMappers[RigIndex - 1]->GetOutputNames(), OutFrameValues[FrameIndex], OutFrameValues[FrameIndex], RigIndex);
			}
		}
	}
	return bValid;
}

bool FRigMapperProcessor::EvaluateFrames(const TArray<FString>& CurveNames, const TArray<FPoseValues>& InFrameValues, TArray<FString>& OutCurveNames,
	TArray<FPoseValues>& OutFrameValues)
{
	if (!IsValid() || !EvaluateFrames(CurveNames, InFrameValues, OutFrameValues))
	{
		return false;
	}
	const TArray<FString>& NewOutputNames = RigMappers.Last()->GetOutputNames();
	OutCurveNames.Reset(NewOutputNames.Num());
	OutCurveNames.Append(NewOutputNames);
	return true;
}

bool FRigMapperProcessor::EvaluateFrames_Interp(const TArray<FString>& CurveNames, const TArray<FPoseValues>& InFrameValues, TArray<FPoseValues>& OutFrameValues, const TArray<FFrameTime>& FrameTimes)
{
	// todo
	if (!IsValid() || !EvaluateFrames(CurveNames, InFrameValues, OutFrameValues))
	{
		return false;
	}
	return true;
}

bool FRigMapperProcessor::EvaluateFrame(const TArray<FString>& CurveNames, const FPoseValues& InCurveValues, FPoseValues& OutCurveValues)
{
	if (!IsValid())
	{
		return false;
	}
	bool bValid = true;
	
	for (int32 RigIndex = 0; RigIndex < RigMappers.Num(); RigIndex++)
	{
		if (RigIndex == 0)
		{
			bValid &= EvaluateFrame_Internal(CurveNames, InCurveValues, OutCurveValues, RigIndex);
		}
		else
		{
			bValid &= EvaluateFrame_Internal(RigMappers[RigIndex - 1]->GetOutputNames(), OutCurveValues, OutCurveValues, RigIndex);
		}
	}

	return true;
}

bool FRigMapperProcessor::EvaluateFrame(const TArray<FString>& CurveNames, const FPoseValues& InCurveValues, TArray<FString>& OutCurveNames,
	FPoseValues& OutCurveValues)
{
	if (!IsValid() || !EvaluateFrame(CurveNames, InCurveValues, OutCurveValues))
	{
		return false;
	}
	const TArray<FString>& NewOutputNames = RigMappers.Last()->GetOutputNames();
	OutCurveNames.Reset(NewOutputNames.Num());
	OutCurveNames.Append(NewOutputNames);
	return true;
}


bool FRigMapperProcessor::EvaluateFrame_Internal(const TArray<FString>& CurveNames, const FPoseValues& InCurveValues, FPoseValues& OutCurveValues, const int32 RigIndex)
{
	if (!RigMappers.IsValidIndex(RigIndex) || !RigMappers[RigIndex].IsValid() || CurveNames.Num() != InCurveValues.Num())
	{
		return false;
	}
	if (IndexCache[RigIndex].Max() != CurveNames.Num())
	{
		IndexCache[RigIndex].Reset(CurveNames.Num());
	}
		
	RigMappers[RigIndex]->SetDirty();

	// Set inputs
	const TArray<FString>& InputNames = RigMappers[RigIndex]->GetInputNames();
		
	for (int32 CurveIndex = 0; CurveIndex < CurveNames.Num(); CurveIndex++)
	{
		// Cache input indices
		if (!IndexCache[RigIndex].IsValidIndex(CurveIndex))
		{
			IndexCache[RigIndex].Add(InputNames.Find(CurveNames[CurveIndex]));
		}

		// Set input from curve
		const int32 InputIndex = IndexCache[RigIndex][CurveIndex];
		if (InputNames.IsValidIndex(InputIndex) && InCurveValues[CurveIndex].IsSet())
		{
			RigMappers[RigIndex]->SetDirectValue(InputIndex, InCurveValues[CurveIndex].GetValue());
		}
	}
	
	RigMappers[RigIndex]->GetOptionalFloatOutputValuesInOrder(OutCurveValues);
	return true;
}
