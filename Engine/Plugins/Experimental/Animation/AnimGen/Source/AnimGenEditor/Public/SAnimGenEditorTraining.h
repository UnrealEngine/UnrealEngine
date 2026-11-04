// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"
#include "UObject/WeakObjectPtr.h"

#define UE_API ANIMGENEDITOR_API

class UAnimGenTrainer;

namespace UE::AnimGen::Editor
{
	class STraining : public SCompoundWidget
	{
	public:

		SLATE_BEGIN_ARGS(STraining) {}
		SLATE_END_ARGS();

		UE_API void Construct(const FArguments& InArgs, UAnimGenTrainer* InTrainer);

	private:

		TWeakObjectPtr<UAnimGenTrainer> Trainer;
	};
}

#undef UE_API
