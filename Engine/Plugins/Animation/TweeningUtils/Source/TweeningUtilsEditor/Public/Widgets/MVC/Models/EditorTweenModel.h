// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TangentFlatteningTweenProxy.h"
#include "TransactionalTweenModelProxy.h"

namespace UE::TweeningUtilsEditor
{
/**
 * Extends TUnderlyingModel with commonly expected shared functionality:
 *	- Undo / redo
 *	- As the tween function squishes the keys vertically, user-specified tangents are flattened.
 *	- TODO UE-234007: Synchronize tween function selection from different editor tools across all instances of the tweener.
 *	- TODO UE-240484: Move preferred function editor UCurveEditorToolsUserSettings to this module.
 *	- In the future this can be extended to remove vertically stacked keys (same keys per frame). For now, no implemented tween function stacks keys.
 *
 * Construct like this:
 *  using FModel = TEditorTweenModel<FFooTweenModel> // FFooTweenModel should inherit from FTweenModel.
 *	const TSharedRef<FModel> TweenModel = MakeShared<FModel>(
 *		WeakCurveEditor,					// TTangentFlatteningTweenProxy arg
 *		Bar									// Any arguments that FFooTweenModel requires for construction
 *	);
 */
template<typename TUnderlyingModel>
using TEditorTweenModel = TTransactionalTweenModelProxy<TTangentFlatteningTweenProxy<TUnderlyingModel>>;
}
