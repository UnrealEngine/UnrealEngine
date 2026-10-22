// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DataAsset.h"
#include "HAL/PlatformTime.h"
#include "GridSampleGrassExclusion.h"
#include "GridSampleGrassSettings.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/Function.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "GridSampleGrassPreset.generated.h"

class UGridSampleGrassComponent;

/** Grass settings shared by grass actors. Actors with the same preset draw as one field, so extra actors cost almost nothing. */
UCLASS(MinimalAPI, BlueprintType)
class UGridSampleGrassPreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UGridSampleGrassPreset();

	UPROPERTY(EditAnywhere, Category = "Grass", meta = (ShowOnlyInnerProperties))
	FGridSampleGrassTuning Tuning;

#if WITH_EDITOR
	//~ Begin UObject Interface
	virtual void PostInitProperties() override;
	virtual void PostLoad() override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	//~ End UObject Interface
#endif
};

/** A grass actor's world-space outline, cached so moving one actor doesn't rebuild the others. */
struct FGridSampleGrassMemberOutline
{
	TArray<FVector2f> PolygonCm;
	FGridSampleGrassChunkPlane Plane;
	FBox BoundsCm = FBox(ForceInit);

	void AppendTo(FGridSampleGrassChunkShapes& Shapes) const
	{
		Shapes.Outlines.Add(PolygonCm, FBox2f(PolygonCm));
		Shapes.Planes.Add(Plane);
		Shapes.BoundsCm += BoundsCm;
	}
};

/** Keeps one hidden grass field per preset, ground and layer, built from the outlines of the grass actors using it. */
UCLASS()
class UGridSampleGrassFieldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Grass components with a preset join its field. */
	void AddMember(UGridSampleGrassComponent* Member);
	void RemoveMember(UGridSampleGrassComponent* Member);
	/** Rebuilds this actor's outline next tick, so moving or streaming many actors costs one update. */
	void MarkMemberDirty(UGridSampleGrassComponent* Member);
	/** The field this actor's grass is drawn in, or null. Runs pending updates first, so it works right after the actor registers. */
	UGridSampleGrassComponent* FindMemberField(const UGridSampleGrassComponent& Member);
	/** Rebuilds the fields of an edited preset in every world. */
	static void NotifyPresetChanged(UGridSampleGrassPreset* Preset);

	//~ Begin UWorldSubsystem Interface
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	//~ End UWorldSubsystem Interface

	//~ Begin FTickableGameObject Interface
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override { return !DirtyMembers.IsEmpty() || !DirtyFields.IsEmpty() || !EmptySinceSeconds.IsEmpty() || (!WaitingForLandscape.IsEmpty() && FPlatformTime::Seconds() >= NextLandscapeCheckSeconds); }
	virtual bool IsTickableInEditor() const override { return true; }
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual TStatId GetStatId() const override;
	//~ End FTickableGameObject Interface

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	/** Preset, ground and layer. Grass actors on the Landscape get their own field since they take heights from the terrain. */
	struct FFieldKey
	{
		TWeakObjectPtr<UGridSampleGrassPreset> Preset;
		bool bLandscape = false;
		/** A field only grows grass on its top outline, so an actor stacked over another moves up into a field of its own. */
		int32 Layer = 0;

		bool operator==(const FFieldKey&) const = default;
		friend uint32 GetTypeHash(const FFieldKey& Key)
		{
			return HashCombineFast(GetTypeHash(Key.Preset), (uint32)Key.Layer * 2u + (uint32)Key.bLandscape);
		}
	};

	struct FMember
	{
		/** The field this outline feeds, unset when it grows nothing. */
		FFieldKey Key;
		FGridSampleGrassMemberOutline Outline;
	};

	void UpdateFields();
	/** Puts each actor of a preset on the lowest layer with nothing stacked under it. */
	void AssignLayers(const UGridSampleGrassPreset& Preset);
	void RebuildField(const FFieldKey& Key, double NowSeconds);
	UGridSampleGrassComponent* FindField(const FFieldKey& Key) const;
	void DestroyFieldsWhere(TFunctionRef<bool(const UGridSampleGrassComponent&)> Predicate);
	/** Destroys every field and forgets every member. */
	void Clear();
	/** Fields belong to no level, so remove them here before the world tears down. */
	void OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources);

	TMap<TWeakObjectPtr<UGridSampleGrassComponent>, FMember> Members;
	TSet<TWeakObjectPtr<UGridSampleGrassComponent>> DirtyMembers;
	TSet<FFieldKey> DirtyFields;
	/** Empty fields stay around a while, so streaming back and forth doesn't recapture the atlas. */
	TMap<TWeakObjectPtr<UGridSampleGrassComponent>, double> EmptySinceSeconds;
	/** Actors flagged for a missing Landscape, rechecked once one loads so the warning clears. */
	TSet<TWeakObjectPtr<UGridSampleGrassComponent>> WaitingForLandscape;
	/** A level that never gets a Landscape would otherwise be searched every frame. */
	double NextLandscapeCheckSeconds = 0.0;

	/** Keeps the fields alive since nothing else owns them. A field is found by its Preset, Enable Heightmap and the layer stored here. */
	UPROPERTY(Transient)
	TMap<TObjectPtr<UGridSampleGrassComponent>, int32> Fields;

	bool bWarnedChunkLimit = false;
	/** FindMemberField runs pending updates, which must not start again from inside one. */
	bool bUpdatingFields = false;
	FDelegateHandle WorldCleanupHandle;
};
