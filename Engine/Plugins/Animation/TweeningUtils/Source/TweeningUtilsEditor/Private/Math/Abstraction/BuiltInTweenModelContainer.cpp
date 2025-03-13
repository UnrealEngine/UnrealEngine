// Copyright Epic Games, Inc. All Rights Reserved.

#include "Math/Abstraction/BuiltInTweenModelContainer.h"

#include "Containers/UnrealString.h"
#include "Framework/Commands/UICommandInfo.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"

namespace UE::TweeningUtilsEditor
{
TOptional<EBlendFunction> FBuiltInTweenModelContainer::GetBlendFunctionType(const FTweenModel& InTweenModelToFind) const
{
	for (int32 Index = 0; Index < Functions.size(); ++Index)
	{
		const TUniquePtr<FTweenModel>& TweenModel = Functions[Index];
		if (&InTweenModelToFind == TweenModel.Get())
		{
			return static_cast<EBlendFunction>(Index);
		}
	}
	return {};
}

const FTweenModel* FBuiltInTweenModelContainer::GetBlendFunction(EBlendFunction InBlendFunction) const
{
	const int32 Index = static_cast<int32>(InBlendFunction);
	return ensure(Index >= 0 && Index < Functions.size()) ? Functions[Index].Get() : nullptr;
}

void FBuiltInTweenModelContainer::ForEachModel(const TFunctionRef<void(FTweenModel&)> InConsumer) const
{
	for (const TUniquePtr<FTweenModel>& TweenModel : Functions)
	{
		if (TweenModel) // Handle that case that the API user that constructed this FBuiltInTweenModelContainer, did not specify this built-in function.
		{
			InConsumer(*TweenModel.Get());
		}
	}
}

FTweenModel* FBuiltInTweenModelContainer::GetModel(int32 InIndex) const
{
	return Functions[InIndex].Get();
}

TSharedPtr<FUICommandInfo> FBuiltInTweenModelContainer::GetCommandForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetCommandForBlendFunction(*Function) : nullptr;
}

const FSlateBrush* FBuiltInTweenModelContainer::GetIconForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetUntintedIconForTweenFunction(*Function) : nullptr;
}

FLinearColor FBuiltInTweenModelContainer::GetColorForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetTintColorForTweenFunction(*Function) : FLinearColor::White;
}

FText FBuiltInTweenModelContainer::GetLabelForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetLabelForBlendFunction(*Function) : FText::GetEmpty();
}
	
FText FBuiltInTweenModelContainer::GetToolTipForModel(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? GetDescriptionForBlendFunction(*Function) : FText::GetEmpty();
}

FString FBuiltInTweenModelContainer::GetModelIdentifier(const FTweenModel& InFunction) const
{
	const TOptional<EBlendFunction> Function = GetBlendFunctionType(InFunction);
	return Function ? BlendFunctionToString(*Function) : FString();
}
}
