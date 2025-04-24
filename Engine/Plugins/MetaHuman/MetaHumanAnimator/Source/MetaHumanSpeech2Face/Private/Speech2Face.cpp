// Copyright Epic Games, Inc. All Rights Reserved.

#include "Speech2Face.h"
#include "Speech2FaceInternal.h"

#include "DataDefs.h"

#if WITH_EDITOR

FSpeech2Face::~FSpeech2Face() = default;

TUniquePtr<FSpeech2Face> FSpeech2Face::Create()
{
	FAudioDrivenAnimationModels DefaultModels;
	return FSpeech2Face::Create(DefaultModels);
}

TUniquePtr<FSpeech2Face> FSpeech2Face::Create(const FAudioDrivenAnimationModels& InModels)
{
	TUniquePtr<FSpeech2FaceInternal> Pimpl = FSpeech2FaceInternal::Create(InModels);

	if (!Pimpl)
	{
		return nullptr;
	}
	return TUniquePtr<FSpeech2Face>(new FSpeech2Face(MoveTemp(Pimpl)));
}

void FSpeech2Face::SetMood(const EAudioDrivenAnimationMood& InMood)
{
	Pimpl->SetMood(InMood);
}

void FSpeech2Face::SetMoodIntensity(const float InMoodIntensity)
{
	Pimpl->SetMoodIntensity(InMoodIntensity);
}

FSpeech2Face::FSpeech2Face(TUniquePtr<FSpeech2FaceInternal> InPimpl) : Pimpl(MoveTemp(InPimpl))
{
	check(Pimpl);
}

bool FSpeech2Face::GenerateFaceAnimation(const FAudioParams& InAudioParams,
	float InOutputAnimationFps,
	bool bInGenerateBlinks,
	TFunction<bool()> InShouldCancelCallback,
	TArray<FAnimationFrame>& OutAnimation,
	TArray<FAnimationFrame>& OutHeadAnimation)
{
	return Pimpl->GenerateFaceAnimation(InAudioParams, InOutputAnimationFps, bInGenerateBlinks, InShouldCancelCallback, OutAnimation, OutHeadAnimation);
}

#endif //WITH_EDITOR

namespace UE::MetaHuman
{
void ReplaceHeadGuiControlsWithRaw(TMap<FString, float>& OutControlMap)
{
	for (const TPair<FString, FString>& GuiToRaw : HeadControlsGuiToRawLookupTable)
	{
		float ControlValue;
		const bool bWasFound = OutControlMap.RemoveAndCopyValue(GuiToRaw.Key, ControlValue);

		if (bWasFound)
		{
			OutControlMap.Emplace(GuiToRaw.Value, ControlValue);
		}
	}
}

TSet<FString> GetMouthOnlyRawControls()
{
	return MouthOnlyRawControls;
}

FTransform GetHeadPoseTransformFromRawControls(const TMap<FString, float>& InAnimationData)
{
	const float* Pitch = InAnimationData.Find(TEXT("mha_head_ik_ctrl.ry"));
	check(Pitch);

	const float* Roll = InAnimationData.Find(TEXT("mha_head_ik_ctrl.rx"));
	check(Roll);

	const float* Yaw = InAnimationData.Find(TEXT("mha_head_ik_ctrl.rz"));
	check(Yaw);

	const float* X = InAnimationData.Find(TEXT("mha_head_ik_ctrl.tx"));
	check(X);

	const float* Y = InAnimationData.Find(TEXT("mha_head_ik_ctrl.ty"));
	check(Y);

	const float* Z = InAnimationData.Find(TEXT("mha_head_ik_ctrl.tz"));
	check(Z);

	if (Pitch && Roll && Yaw && X && Y && Z)
	{
		FRotator Rotator;
		Rotator.Pitch = *Pitch;
		Rotator.Roll = *Roll;
		Rotator.Yaw = *Yaw;

		FVector Translation;
		Translation.X = *X;
		Translation.Y = *Y;
		Translation.Z = *Z;

		// 90 degree rotation here seems to be required here to have the face pointing the right way in the viewport. 
		FTransform HeadPoseTransform = FTransform(FRotator(0, 90, 0)) * FTransform(Rotator, Translation);
		return HeadPoseTransform;
	}

	return FTransform::Identity;
}

} // namespace UE::MetaHuman
