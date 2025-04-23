// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/RingBuffer.h"
#include "IAudioMotorModelDebugger.h"
#include "SlateIM.h"

namespace AudioMotorModelDebug
{
	class IParamGraph
	{
	public:

		virtual ~IParamGraph() = default;
		
		virtual void Draw() = 0;
		virtual void SetScale(const float InScale) = 0;
		virtual void SetNumFrames(const uint32 InNumFrames) = 0;
	};

	struct FParamGraphSettings
	{
		FDoubleRange GraphRange = FDoubleRange(0, 1);
		FLinearColor GraphLineColor = FLinearColor::MakeRandomColor();
		bool bAdaptive = true;
	};
	
	template <typename ParamType>
	class FParamGraph : public IParamGraph
	{
	public:
		
		FParamGraph(const FName& InParamName, const ParamType* InParamToDraw, const FParamGraphSettings& InGraphSettings = FParamGraphSettings())
			: ParamName(InParamName)
			, ParamToDraw(InParamToDraw)
			, GraphRange(InGraphSettings.GraphRange)
			, GraphLineColor(InGraphSettings.GraphLineColor)
			, bIsAdaptive(InGraphSettings.bAdaptive)
		{}

		virtual void Draw() override
		{
			if(ParamToDraw == nullptr)
			{
				return;
			}
	
			if (GraphValues.Num() >= NumFrames)
			{
				GraphValues.PopFront();
			}

			const double ParamValue = *ParamToDraw;
	
			GraphValues.Emplace(ParamValue);

			SlateIM::Padding(FMargin(1, 1));

			SlateIM::BeginVerticalStack();
			{
				SlateIM::BeginHorizontalStack();
				{
					SlateIM::Text(ParamName.ToString(), GraphLineColor);
					SlateIM::Text(FString::Printf(TEXT("%0.3lf"), ParamValue), GraphLineColor);
				}
				SlateIM::EndHorizontalStack();


				SlateIM::BeginHorizontalStack();

				SlateIM::MaxHeight(100.f * Scale);
				SlateIM::MaxWidth(200.f * Scale);

				
				SlateIM::BeginGraph();

				if(ParamValue > GraphRange.GetUpperBoundValue())
				{
					GraphRange.SetUpperBoundValue(ParamValue);
				}
				
				if(ParamValue < GraphRange.GetLowerBoundValue())
				{
					GraphRange.SetLowerBoundValue(ParamValue);
				}
				
				SlateIM::GraphLine(GraphValues.Compact(), GraphLineColor, 3.f, GraphRange);
				SlateIM::EndGraph();
				
				SlateIM::BeginVerticalStack();
				SlateIM::Padding(FMargin(0, 0));
				SlateIM::VAlign(VAlign_Top);
				SlateIM::Text(FString::Printf(TEXT("%0.3lf"), GraphRange.GetUpperBoundValue()), GraphLineColor);
				SlateIM::Fill();
				SlateIM::VAlign(VAlign_Bottom);
				SlateIM::Text(FString::Printf(TEXT("%0.3lf"), GraphRange.GetLowerBoundValue()), GraphLineColor);
				SlateIM::EndVerticalStack();

				
				SlateIM::EndHorizontalStack();

				
			}
			SlateIM::EndVerticalStack();

		}

		virtual void SetScale(const float InScale) override
		{
			Scale = InScale;
		}

		virtual void SetNumFrames(const uint32 InNumFrames) override
		{
			int32 ClampedInNumFrames = FMath::Clamp(InNumFrames, 0, NumFramesMax);
			
			if(ClampedInNumFrames < NumFrames)
			{
				int32 FramesToPop = FMath::Abs(NumFrames - ClampedInNumFrames);
				GraphValues.Pop(FramesToPop);	
			}
			
			NumFrames = ClampedInNumFrames;
		}

	private:
		const FName ParamName;
		const ParamType* ParamToDraw;

		FDoubleRange GraphRange;
		FLinearColor GraphLineColor;

		bool bIsAdaptive = false;
		
		TRingBuffer<double> GraphValues;

		float Scale = 1.f;
		int32 NumFrames = 100;
		uint32 NumFramesMax = 1000;
		
	};
}

