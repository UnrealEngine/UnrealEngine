// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Components/ActorComponent.h"
#include "VerseTagTypeInfoContainer.h"

#include "VerseTagMarkupComponent.generated.h"

#define UE_API VERSETAGS_API

// Store for the Verse tags placed on an actor in the editor, and the authoritative source for them until the
// actor migrates to entity-backed tags, at which point this component unregisters itself so the actor is only
// ever found through one index. See VerseTagEntityBacking.h for when migration happens.
UCLASS(MinimalAPI, meta = (BlueprintSpawnableComponent))
class UVerseTagMarkupComponent : public UActorComponent
{
	GENERATED_BODY()

public:

	UE_API UVerseTagMarkupComponent();

	//~UActorComponent interface
	UE_API virtual void InitializeComponent() override;
	UE_API virtual void UninitializeComponent() override;
	//~End of UActorComponent interface

	// Returns the authored tag type infos, used to seed the entity tag_component when the actor migrates.
	UE_API void GetTagTypeInfos(FVerseTagTypeInfoContainer& TagTypeInfos) const;

	// Authored-tag queries, expanded to include parent tag types. These never reflect runtime changes, so for
	// a migrated actor read through the entity's tag_component instead.
	UE_API bool ContainsTag(const FVerseTagTypeInfo& TagTypeInfo) const;
	UE_API bool ContainsAllTags(const FVerseTagTypeInfoContainer& TagTypeInfos) const;
	UE_API bool ContainsAnyTag(const FVerseTagTypeInfoContainer& TagTypeInfos) const;

	// True if any tags were authored on this component.
	bool HasAuthoredTags() const { return InternalTags.Num() > 0; }

	// Registers/unregisters the authored tags with the tagged-object query subsystem. Both are idempotent, so
	// migration can call Unregister unconditionally to keep the actor out of both indices.
	UE_API void Register();
	UE_API void Unregister();

#if WITH_EDITOR
	UE_API bool IsInPIEorSIE();
	UE_API virtual void PreEditChange(FProperty* PropertyThatWillChange) override;
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR

protected:

	UPROPERTY(EditAnywhere, DisplayName = "Tags", Category = Tags, meta = (ShowOnlyInnerProperties))
	FVerseTagTypeInfoContainer InternalTags;
};

#undef UE_API
