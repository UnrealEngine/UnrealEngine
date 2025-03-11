// Copyright Epic Games, Inc. All Rights Reserved.

#include "Speech2Face.h"
#include "Speech2FaceInternal.h"


#if WITH_EDITOR

FSpeech2Face::~FSpeech2Face() = default;

TUniquePtr<FSpeech2Face> FSpeech2Face::Create()
{
	FAudioDrivenAnimationModels DefaultModels;
	return FSpeech2Face::Create(DefaultModels);
}

TUniquePtr<FSpeech2Face> FSpeech2Face::Create(const FAudioDrivenAnimationModels& InAudioDrivenAnimationModels)
{
	TUniquePtr<FSpeech2FaceInternal> Pimpl = FSpeech2FaceInternal::Create(InAudioDrivenAnimationModels);

	if (!Pimpl)
	{
		return nullptr;
	}
	return TUniquePtr<FSpeech2Face>(new FSpeech2Face(MoveTemp(Pimpl)));
}

FSpeech2Face::FSpeech2Face(TUniquePtr<FSpeech2FaceInternal> InPimpl) : Pimpl(MoveTemp(InPimpl))
{
}

bool FSpeech2Face::GenerateFaceAnimation(const FAudioParams& InAudioParams,
										 float InOutputAnimationFps,
										 bool bInGenerateBlinks,
										 TFunction<bool()> InShouldCancelCallback,
										 TArray<FAnimationFrame>& OutAnimation)
{
	return Pimpl->GenerateFaceAnimation(InAudioParams, InOutputAnimationFps, bInGenerateBlinks, InShouldCancelCallback, OutAnimation);
}

#endif //WITH_EDITOR