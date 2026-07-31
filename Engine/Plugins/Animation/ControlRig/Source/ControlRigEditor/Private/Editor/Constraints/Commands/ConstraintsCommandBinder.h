// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/UICommandList.h"
#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::ControlRigEditor
{
class FActorPickingViewModel;
class FConstraintCreationViewModel;
class FConstraintsAutoModeViewModel;
struct FConstraintsViewModels;

/** Binds the constraints editor commands to the relevant view models. */
class FConstraintsCommandBinder : public FNoncopyable
{
public:

	explicit FConstraintsCommandBinder(const FConstraintsViewModels& InViewModels);

	const TSharedRef<FUICommandList>& GetCommandList() const { return CommandList; }

private:

	/** Drives the constraint creation form; target of the swap and create commands. */
	const TSharedRef<FConstraintCreationViewModel> CreationViewModel;
	/** Owns the selection auto mode; target of the auto mode commands. */
	const TSharedRef<FConstraintsAutoModeViewModel> AutoModeViewModel;
	/** Fills the child / parent from the selection; target of the pick commands. */
	const TSharedRef<FActorPickingViewModel> ActorPickingViewModel;

	/** Holds our command bindings. */
	const TSharedRef<FUICommandList> CommandList;
};
}
