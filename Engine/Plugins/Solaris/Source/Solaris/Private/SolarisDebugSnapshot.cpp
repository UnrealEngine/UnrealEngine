// Copyright Epic Games, Inc. All Rights Reserved.

#include "SolarisDebugSnapshot.h"
#include "UObject/Stack.h"
#include "ULangUEUtils.h"
#include "UObject/StrProperty.h"

FSolarisDebugSnapshot::FSolarisDebugSnapshot(const UObject* ActiveObject, const FFrame& StackFrame, int RecursionDepth)
{
	static FSolarisStackFrame::EId CurrentStackFrameId = FSolarisStackFrame::EId(0);

	Aggregates.Reserve(64);

	for (const FFrame* Frame = &StackFrame; Frame; Frame = Frame->PreviousFrame)
	{
		CurrentStackFrameId = FSolarisStackFrame::EId(int32(CurrentStackFrameId) + 1);
		CodeSkipSizeType ByteCodeOffset = CodeSkipSizeType(Frame->Code - Frame->Node->Script.GetData() - 1);
		int32 AggregateIndexParams = RecursivelyGatherAggregate(Frame->Node, Frame->Locals, true, RecursionDepth);
		int32 AggregateIndexLocals = RecursivelyGatherAggregate(Frame->Node, Frame->Locals, false, RecursionDepth);
		int32 AggregateIndexSelf = INDEX_NONE;
		if (Frame->Object && !Frame->Object->HasAllFlags(RF_ClassDefaultObject))
		{
			AggregateIndexSelf = RecursivelyGatherAggregate(Frame->Object->GetClass(), Frame->Object, TOptional<bool>(), RecursionDepth);
		}
		StackFrames.Add({ CurrentStackFrameId, ByteCodeOffset, Frame->Node, AggregateIndexParams, AggregateIndexLocals, AggregateIndexSelf });
	}
}

int32 FSolarisDebugSnapshot::RecursivelyGatherAggregate(UStruct* Struct, void* Data, TOptional<bool> bParamFilter, int RecursionDepth)
{
	if (RecursionDepth <= 0)
	{
		return INDEX_NONE;
	}

	int32 AggregateIndex = Aggregates.Num();
	FSolarisAggregate* NewAggregate = &Aggregates.Emplace_GetRef();
	for (TFieldIterator<FProperty> PropertyIt(Struct); PropertyIt; ++PropertyIt)
	{
		if (!(PropertyIt->PropertyFlags & CPF_ReturnParm))
		{
			bool bParam = ((PropertyIt->PropertyFlags & CPF_ParmFlags) != 0);
			if (!bParamFilter || bParam == *bParamFilter)
			{
				const uint8* ValueData = (uint8*)Data + PropertyIt->GetOffset_ForInternal();
				if (PropertyIt->IsA<FBoolProperty>())
				{
					NewAggregate->Variables.Add({ PropertyIt->GetFName(), *ValueData ? "true" : "false", INDEX_NONE, bParam });
				}
				else if (PropertyIt->IsA<FIntProperty>())
				{
					NewAggregate->Variables.Add({ PropertyIt->GetFName(), uLang::CUTF8String("%d", *(const int32*)ValueData), INDEX_NONE, bParam });
				}
				else if (PropertyIt->IsA<FFloatProperty>())
				{
					NewAggregate->Variables.Add({ PropertyIt->GetFName(), uLang::CUTF8String("%f", *(const float*)ValueData), INDEX_NONE, bParam });
				}
				else if (PropertyIt->IsA<FStrProperty>())
				{
					NewAggregate->Variables.Add({ PropertyIt->GetFName(), uLang::CUTF8String("\"%s\"", *FULangConversionUtils::FStringToULangStr(*(const FString*)ValueData)), INDEX_NONE, bParam });
				}
				else if (PropertyIt->IsA<FObjectProperty>())
				{
					FSolarisVariable NewVariable{
						PropertyIt->GetFName(),
						*(UObject* const*)ValueData ? "{...}" : "null",
						*(UObject* const*)ValueData
							? RecursivelyGatherAggregate(static_cast<FObjectProperty*>(*PropertyIt)->PropertyClass, *(UObject* const*)ValueData, false, RecursionDepth - 1)
							: INDEX_NONE,
						bParam };
					// Update the pointer as the array might have grown and reallocated itself
					NewAggregate = &Aggregates[AggregateIndex];
					NewAggregate->Variables.Add(MoveTemp(NewVariable));
				}
			}
		}
	}
	return AggregateIndex;
}
