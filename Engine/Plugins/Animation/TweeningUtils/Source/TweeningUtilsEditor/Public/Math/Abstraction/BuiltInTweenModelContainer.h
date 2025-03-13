// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ITweenModelContainer.h"
#include "KeyBlendingAbstraction.h"
#include "Math/Models/TweenModel.h"
#include "Templates/UniquePtr.h"

#include <array>
#include <type_traits>

namespace UE::TweeningUtilsEditor
{
/** Contains all the functions from this module, i.e. those specified by EBlendFunction.  */
class TWEENINGUTILSEDITOR_API FBuiltInTweenModelContainer : public ITweenModelContainer
{
public:
	
	using FTweenArray = std::array<TUniquePtr<FTweenModel>, static_cast<int32>(EBlendFunction::Num)>;

	explicit FBuiltInTweenModelContainer(FTweenArray InTweenModels) : Functions(MoveTemp(InTweenModels)) {}
	/** Util constructs the tween models using a factory function. */
	template<typename TConstructTweenModel> requires std::is_invocable_r_v<TUniquePtr<FTweenModel>, TConstructTweenModel, EBlendFunction>
	explicit FBuiltInTweenModelContainer(TConstructTweenModel&& InMakeTweenModel);

	/** @return Gets the type of blend function the tween function corresponds to, or unset if you pass in a function not owned by this container. */
	TOptional<EBlendFunction> GetBlendFunctionType(const FTweenModel& InTweenModelToFind) const;

	/** @return The blend function identified by the enum. */
	const FTweenModel* GetBlendFunction(EBlendFunction InBlendFunction) const;

	//~ Begin FTweenModelContainer Interface
	virtual void ForEachModel(const TFunctionRef<void(FTweenModel&)> InConsumer) const override;
	virtual FTweenModel* GetModel(int32 InIndex) const override;
	virtual int32 NumModels() const override { return Functions.size(); }
	virtual TSharedPtr<FUICommandInfo> GetCommandForModel(const FTweenModel& InTweenModel) const override;
	virtual const FSlateBrush* GetIconForModel(const FTweenModel& InTweenModel) const override;
	virtual FLinearColor GetColorForModel(const FTweenModel& InTweenModel) const override;
	virtual FText GetLabelForModel(const FTweenModel& InTweenModel) const override;
	virtual FText GetToolTipForModel(const FTweenModel& InTweenModel) const override;
	virtual FString GetModelIdentifier(const FTweenModel& InTweenModel) const override;
	//~ Begin FTweenModelContainer Interface

private:

	/** The built-in functions. */
	const FTweenArray Functions;
};

template <typename TConstructTweenModel> requires std::is_invocable_r_v<TUniquePtr<FTweenModel>, TConstructTweenModel, EBlendFunction>
FBuiltInTweenModelContainer::FBuiltInTweenModelContainer(TConstructTweenModel&& InMakeTweenModel)
	: FBuiltInTweenModelContainer([&InMakeTweenModel]
	{
		FTweenArray Array;
		int32 Index = 0;
		ForEachBlendFunction([&InMakeTweenModel, &Array, &Index](EBlendFunction BlendFunction)
		{
			Array[Index] = InMakeTweenModel(BlendFunction);
			++Index;
		});
		return Array;
	}())
{}
}
