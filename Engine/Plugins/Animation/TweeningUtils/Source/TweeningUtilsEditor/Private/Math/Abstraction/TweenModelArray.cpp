// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/Abstraction/TweenModelArray.h"

#include "Containers/UnrealString.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

namespace UE::TweeningUtilsEditor
{
TOptional<EBlendFunction> FTweenModelArray::GetBlendFunctionType(const FTweenModel& InTweenModelToFind) const
{
	for (int32 Index = 0; Index < Models.size(); ++Index)
	{
		const TUniquePtr<FTweenModel>& TweenModel = Models[Index];
		if (&InTweenModelToFind == TweenModel.Get())
		{
			return static_cast<EBlendFunction>(Index);
		}
	}
	return {};
}

const FTweenModel* FTweenModelArray::GetBlendFunction(EBlendFunction InBlendFunction) const
{
	const int32 Index = static_cast<int32>(InBlendFunction);
	return ensure(Index >= 0 && Index < Models.size()) ? Models[Index].Get() : nullptr;
}

void FTweenModelArray::ForEachModel(const TFunctionRef<void(FTweenModel&)> InConsumer) const
{
	for (const TUniquePtr<FTweenModel>& TweenModel : Models)
	{
		if (TweenModel) // Handle that case that the API user that constructed this FBuiltInTweenModelContainer, did not specify this built-in function.
		{
			InConsumer(*TweenModel.Get());
		}
	}
}

FTweenModel* FTweenModelArray::GetModel(int32 InIndex) const
{
	return Models[InIndex].Get();
}

TSharedPtr<FUICommandInfo> FTweenModelArray::GetCommandForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetCommandForBlendFunction(*Function) : nullptr;
}

const FSlateBrush* FTweenModelArray::GetIconForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetUntintedIconForTweenFunction(*Function) : nullptr;
}

FLinearColor FTweenModelArray::GetColorForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetTintColorForTweenFunction(*Function) : FLinearColor::White;
}

FText FTweenModelArray::GetLabelForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetLabelForBlendFunction(*Function) : FText::GetEmpty();
}
	
FText FTweenModelArray::GetToolTipForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetDescriptionForBlendFunction(*Function) : FText::GetEmpty();
}

FString FTweenModelArray::GetModelIdentifier(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? BlendFunctionToString(*Function) : FString();
}
}
