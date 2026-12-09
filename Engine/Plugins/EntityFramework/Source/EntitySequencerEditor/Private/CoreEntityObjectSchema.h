// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "ISequencerObjectSchema.h"

class FMenuBuilder;
template<class> class TSubclassOf;

namespace verse
{
	class entity;
	class component;
}

namespace UE::Sequencer
{

class FCoreEntityObjectSchema : public IObjectSchema
{
public:

	UObject* GetParentObject(UObject* Object) const override;
	FObjectSchemaRelevancy GetRelevancy(const UObject* InObject) const override;
	TSharedPtr<FExtender> ExtendObjectBindingMenu(TSharedRef<FUICommandList> CommandList, TWeakPtr<ISequencer> WeakSequencer, TArrayView<UObject* const> ContextSensitiveObjects) const override;
	UObject* GetRedirectedBoundObject(UObject* Object) const override;
	FText GetPrettyName(const UObject* Object) const override;

private:
	void HandleTrackMenuExtensionAddTrack(FMenuBuilder& AddTrackMenuBuilder, TWeakPtr<ISequencer> WeakSequencer, TArray<verse::entity*> Entity) const;
	void HandleAddComponentActionExecute(TSubclassOf<verse::component> ComponentType, TWeakPtr<ISequencer> WeakSequencer, TArray<verse::entity*> Entities) const;
};

} // namespace UE::Sequencer