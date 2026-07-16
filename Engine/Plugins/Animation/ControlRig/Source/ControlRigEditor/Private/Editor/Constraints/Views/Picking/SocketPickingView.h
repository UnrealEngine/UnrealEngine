// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Templates/UnrealTemplate.h"

namespace UE::ControlRigEditor
{
class FActorPickingViewModel;
struct FRequestPickSocketArgs;

/** Opens the socket-chooser popup when the actor-picking view model requests it (OnRequestPickSocket). */
class FSocketPickingView : public FNoncopyable
{
public:

	explicit FSocketPickingView(const TSharedRef<FActorPickingViewModel>& InActorPickingViewModel);
	~FSocketPickingView();

private:

	const TSharedRef<FActorPickingViewModel> ActorPickingViewModel;

	/** Opens the socket chooser for the requested actor, falling back to the whole actor when it has no sockets. */
	void OnRequestPickSocket(const FRequestPickSocketArgs& InArgs) const;
};
}
