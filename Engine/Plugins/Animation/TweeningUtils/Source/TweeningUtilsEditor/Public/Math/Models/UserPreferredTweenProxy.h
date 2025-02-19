// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FunctionBasedTweenModel.h"
#include "Math/Abstraction/ITweenFunctionContainer.h"
#include "UObject/NameTypes.h"
#include "TweeningToolsUserSettings.h"
#include <type_traits>

namespace UE::TweeningUtilsEditor
{
/** Updates the user config with the last selected tween function whenever it is changed.  */
template<typename TBase> requires std::is_base_of_v<FFunctionBasedTweenModel, TBase>
class TUserPreferredTweenProxy : public TBase
{
public:

	template<typename... TArg>
	explicit TUserPreferredTweenProxy(FName InFeatureName, const ITweenFunctionContainer& InOwningFunctionContainer UE_LIFETIMEBOUND, TArg&&... Arg)
		: TBase(Forward<TArg>(Arg)...)
		, FeatureName(InFeatureName)
		, OwningFunctionContainer(InOwningFunctionContainer)
	{
		// If there's a preferred function saved, load that up as default.
		const FString* PreferredFunctionId = UTweeningToolsUserSettings::Get()->GetPreferredTweenFunction(FeatureName);
		const ITweenFunction* PreferredFunction = PreferredFunctionId
			? OwningFunctionContainer.FindFunctionByIdentifier(*PreferredFunctionId) : nullptr;
		if (PreferredFunction)
		{
			TBase::SetTweenFunction(*PreferredFunction);
		}
	}

	//~ Begin FTweenModel Interface
	virtual void SetTweenFunction(const ITweenFunction& InTweenFunction UE_LIFETIMEBOUND)
	{
		const bool bIsContained = OwningFunctionContainer.IsValidIndex(OwningFunctionContainer.IndexOf(InTweenFunction));
		FString FunctionId = OwningFunctionContainer.GetFunctionIdentifier(InTweenFunction);
		if (ensureMsgf(bIsContained, TEXT("InTweenFunction is not in ITweenFunctionContainer!")) && !FunctionId.IsEmpty())
		{
			UTweeningToolsUserSettings::Get()->SetPreferredTweenFunction(FeatureName, MoveTemp(FunctionId));
		}
		
		TBase::SetTweenFunction(InTweenFunction);
	}
	//~ Begin FTweenModel Interface

private:

	/** The key under which the tween function will be saved. */
	const FName FeatureName;
	/** The function container from which InTweenFunction originates. You're supposed to ensure that the function container outlives this object.*/
	const ITweenFunctionContainer& OwningFunctionContainer;
};
}
