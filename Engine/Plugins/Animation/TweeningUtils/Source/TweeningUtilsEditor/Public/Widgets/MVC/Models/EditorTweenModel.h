// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TangentFlatteningTweenProxy.h"
#include "TransactionalTweenModelProxy.h"
#include "UserPreferredTweenProxy.h"

#include <type_traits>

namespace UE::TweeningUtilsEditor
{
/**
 * Extends TUnderlyingModel with commonly expected shared functionality:
 *	- Undo / redo
 *	- Keeps track of the last selected function and saves it in UTweeningToolsUserSettings.
 *	- As the tween function squishes the keys vertically, user-specified tangents are flattened.
 *	- TODO UE-234007: Synchronize tween function selection from different editor tools across all instances of the tweener.
 *	- In the future this can be extended to remove vertically stacked keys (same keys per frame). For now, no implemented tween function stacks keys.
 *
 * Construct like this:
 *  using FModel = TEditorTweenModel<FFooTweenModel> // FFooTweenModel should inherit from FTweenModel.
 *	const TSharedRef<FModel> TweenModel = MakeShared<FModel>(
 *		TEXT("YourFeatureName"), FunctionContainer	// TUserPreferredTweenProxy
 *		WeakCurveEditor,							// TTangentFlatteningTweenProxy arg
 *		Bar											// Any arguments that FFooTweenModel requires for construction
 *	);
 */
template<typename TUnderlyingModel> requires std::is_base_of_v<FFunctionBasedTweenModel, TUnderlyingModel> // required by TUserPreferredTweenProxy.
using TEditorTweenModel = TTransactionalTweenModelProxy<TUserPreferredTweenProxy<TTangentFlatteningTweenProxy<TUnderlyingModel>>>;
}
