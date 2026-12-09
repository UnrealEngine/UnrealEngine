// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Nodes/AnimationUtilNodes.h"

#include "GuiToRawControlsUtils.h"

namespace UE::MetaHuman::Pipeline
{

FAnimationMergeNode::FAnimationMergeNode(const FString& InName) : FNode("AnimationMerge", InName)
{
	Pins.Add(FPin("Animation In 1", EPinDirection::Input, EPinType::Animation, 0));
	Pins.Add(FPin("Animation In 2", EPinDirection::Input, EPinType::Animation, 1));
	Pins.Add(FPin("Animation Out", EPinDirection::Output, EPinType::Animation));
}

bool FAnimationMergeNode::Process(const TSharedPtr<FPipelineData>& InPipelineData)
{
	const FFrameAnimationData& Animation0 = InPipelineData->GetData<FFrameAnimationData>(Pins[0]);
	const FFrameAnimationData& Animation1 = InPipelineData->GetData<FFrameAnimationData>(Pins[1]);

	FFrameAnimationData Output;

	if (Animation0.AnimationQuality == EFrameAnimationQuality::Undefined && Animation1.AnimationQuality == EFrameAnimationQuality::Undefined)
	{
		UE_LOGF(LogMetaHumanPipeline, Warning, "Both animation inputs (%ls and %ls) are invalid", *Animation0Name, *Animation1Name);
		Output = Animation0;
	}
	else if (Animation0.AnimationQuality != EFrameAnimationQuality::Undefined && Animation1.AnimationQuality == EFrameAnimationQuality::Undefined)
	{
		UE_LOGF(LogMetaHumanPipeline, Warning, "Second animation input (%ls) is invalid", *Animation1Name);
		Output = Animation0;
	}
	else if (Animation0.AnimationQuality == EFrameAnimationQuality::Undefined && Animation1.AnimationQuality != EFrameAnimationQuality::Undefined)
	{
		UE_LOGF(LogMetaHumanPipeline, Warning, "First animation input (%ls) is invalid", *Animation0Name);
		Output = Animation1;
	}
	else
	{
		Output = Animation0;

		for (const auto& Control : Animation1.AnimationData)
		{
			if (Output.AnimationData.Contains(Control.Key))
			{
				Output.AnimationData[Control.Key] = Control.Value;
			}
			else
			{
				InPipelineData->SetErrorNodeCode(ErrorCode::UnknownControlValue);
				InPipelineData->SetErrorNodeMessage(TEXT("Unknown control value: ") + Control.Key);
				return false;
			}
		}

		if (Output.AudioProcessingMode == EAudioProcessingMode::Undefined)
		{
			Output.AudioProcessingMode = Animation1.AudioProcessingMode;
		}

		Output.AnimationQuality = FMath::Min(Animation0.AnimationQuality, Animation1.AnimationQuality);
	}

	InPipelineData->SetData<FFrameAnimationData>(Pins[2], MoveTemp(Output));

	return true;
}


FHeadPoseAndCurvesMergeNode::FHeadPoseAndCurvesMergeNode(const FString& InName) : FNode("HeadPoseAndCurvesMerge", InName)
{
	Pins.Add(FPin("Head Pose Animation In", EPinDirection::Input, EPinType::Animation, 0));
	Pins.Add(FPin("Curves Animation In", EPinDirection::Input, EPinType::Animation, 1));
	Pins.Add(FPin("Animation Out", EPinDirection::Output, EPinType::Animation));
}

bool FHeadPoseAndCurvesMergeNode::Process(const TSharedPtr<FPipelineData>& InPipelineData)
{
	const FFrameAnimationData& HeadPoseAnimation = InPipelineData->GetData<FFrameAnimationData>(Pins[0]);
	const FFrameAnimationData& CurvesAnimation = InPipelineData->GetData<FFrameAnimationData>(Pins[1]);

	FFrameAnimationData Output;

	if (HeadPoseAnimation.AnimationQuality == EFrameAnimationQuality::Undefined)
	{
		Output = HeadPoseAnimation;
	}
	else if (CurvesAnimation.AnimationQuality == EFrameAnimationQuality::Undefined)
	{
		// The curve source failed to solve this frame, e.g. no face was detected. Keep the tracked frame rather than
		// dropping it, otherwise the later stages would skip a frame the tracker did solve.
		Output = HeadPoseAnimation;
	}
	else
	{
		Output = HeadPoseAnimation;
		Output.AnimationData = CurvesAnimation.AnimationData;
		Output.RawAnimationData = CurvesAnimation.RawAnimationData;

		if (Output.RawAnimationData.IsEmpty())
		{
			// The curves are rig raw controls that were smoothed one control at a time. Most rig controls are split in two,
			// a raw control for the positive half and another for the negative half (e.g. CTRL_expressions_mouthLipsThinInwardDL
			// and CTRL_expressions_mouthLipsThickInwardDL), so as a signed value passes through zero the smoothing leaves both
			// halves slightly non-zero, and it can push a value just outside its range. The rig cannot represent that and the
			// offline filter, which converts raw controls back to the rig's gui controls, reports the inconsistency
			// ("gui control ... is not uniquely determined") and resolves it by arbitrarily favouring the value nearest zero.
			// Project the curves back onto what the rig can represent first: the two halves are netted (positive - negative) and
			// the result is clamped to the control's range. The set of curves is unchanged and curves that are already
			// consistent are unchanged. This is done here, rather than in the smoothing node, so that other users of that node
			// (e.g. the MediaToMotion mono face solve) are not changed.
			Output.AnimationData = GuiToRawControlsUtils::ProjectRawControlsOntoRig(CurvesAnimation.AnimationData);

			// The offline filter reads the raw controls, which use the rig's dotted names (CTRL_expressions.browDownL), but
			// the realtime solver only supplies the converted names (CTRL_expressions_browDownL). Without these the filter
			// sees no controls and the filtered animation is left with the head pose only.
			static const FString ExpressionsPrefix = TEXT("CTRL_expressions_");

			for (const TPair<FString, float>& Curve : Output.AnimationData)
			{
				FString RawName = Curve.Key;

				if (RawName.StartsWith(ExpressionsPrefix, ESearchCase::CaseSensitive))
				{
					RawName[ExpressionsPrefix.Len() - 1] = TEXT('.');
				}

				Output.RawAnimationData.Add(MoveTemp(RawName), Curve.Value);
			}
		}
		Output.AnimationQuality = FMath::Min(HeadPoseAnimation.AnimationQuality, CurvesAnimation.AnimationQuality);
	}

	InPipelineData->SetData<FFrameAnimationData>(Pins[2], MoveTemp(Output));

	return true;
}
}
