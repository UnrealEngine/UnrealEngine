// Copyright Epic Games, Inc. All Rights Reserved.

#include "GridSampleGrassPreset.h"

#include "Algo/Sort.h"
#include "Components/SplineComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GridSampleGrassComponent.h"
#include "LandscapeProxy.h"
#include "Misc/App.h"
#include "Polygon2.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UObjectIterator.h"

namespace
{
	/** How long an empty field waits before going away, in case an actor streams back in. */
	constexpr double FieldKeepAliveSeconds = 10.0;
	/** How often grass actors waiting for a Landscape look for one again. */
	constexpr double LandscapeRecheckSeconds = 1.0;

	/** True when two outlines overlap and one sits more than a blade above the other, so sharing a field would leave the lower one bare. */
	bool AreStacked(const FGridSampleGrassMemberOutline& A, const FGridSampleGrassMemberOutline& B, float MaxBladeHeightCm)
	{
		const FBox2D Overlap = FBox2D(FVector2D(A.BoundsCm.Min), FVector2D(A.BoundsCm.Max)).Overlap(FBox2D(FVector2D(B.BoundsCm.Min), FVector2D(B.BoundsCm.Max)));
		if (!Overlap.bIsValid || Overlap.GetArea() <= 0.0)
		{
			return false;
		}
		// Planes are flat, so the biggest gap is at a corner of the overlap box.
		float MaxGapCm = 0.0f;
		for (int32 Corner = 0; Corner < 4; ++Corner)
		{
			const FVector2f PointCm(FVector2D((Corner & 1) ? Overlap.Max.X : Overlap.Min.X, (Corner & 2) ? Overlap.Max.Y : Overlap.Min.Y));
			MaxGapCm = FMath::Max(MaxGapCm, FMath::Abs(A.Plane.GetHeightCm(PointCm) - B.Plane.GetHeightCm(PointCm)));
		}
		if (MaxGapCm <= MaxBladeHeightCm)
		{
			return false;
		}
		// The exact test gets slow with many points. Past this, assume stacked, an extra field is harmless.
		constexpr int64 MaxOverlapTestPairs = 1024 * 1024;
		return (int64)A.PolygonCm.Num() * B.PolygonCm.Num() > MaxOverlapTestPairs || UE::Geometry::FPolygon2f(A.PolygonCm).Overlaps(UE::Geometry::FPolygon2f(B.PolygonCm));
	}
}

UGridSampleGrassPreset::UGridSampleGrassPreset()
{
	// Same defaults as a new grass actor, materials included.
	Tuning = GetDefault<UGridSampleGrassComponent>()->Tuning;
}

#if WITH_EDITOR
void UGridSampleGrassPreset::PostInitProperties()
{
	Super::PostInitProperties();
	// The read-only summaries aren't saved, so fill them here for new presets and in PostLoad for loaded ones.
	if (!HasAnyFlags(RF_ClassDefaultObject) && GIsEditor && !IsRunningCommandlet())
	{
		GridSampleGrassEditing::RefreshResolvedSummaries(Tuning);
	}
}

void UGridSampleGrassPreset::PostLoad()
{
	Super::PostLoad();
	if (GIsEditor && !IsRunningCommandlet())
	{
		GridSampleGrassEditing::RefreshResolvedSummaries(Tuning);
	}
}

void UGridSampleGrassPreset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	GridSampleGrassEditing::SanitizeTuning(Tuning);
	GridSampleGrassEditing::RefreshResolvedSummaries(Tuning);
	Super::PostEditChangeProperty(PropertyChangedEvent);
	// Don't rebuild every field on each step of a slider drag.
	if (!(PropertyChangedEvent.ChangeType & EPropertyChangeType::Interactive))
	{
		UGridSampleGrassFieldSubsystem::NotifyPresetChanged(this);
	}
}
#endif

void UGridSampleGrassFieldSubsystem::AddMember(UGridSampleGrassComponent* Member)
{
	Members.FindOrAdd(Member);
	DirtyMembers.Add(Member);
}

void UGridSampleGrassFieldSubsystem::RemoveMember(UGridSampleGrassComponent* Member)
{
	// Every grass component calls this, but only members affect a field.
	FMember Removed;
	if (Members.RemoveAndCopyValue(Member, Removed))
	{
		DirtyMembers.Remove(Member);
		WaitingForLandscape.Remove(Member);
		if (Removed.Key.Preset.IsValid())
		{
			DirtyFields.Add(Removed.Key);
		}
	}
}

void UGridSampleGrassFieldSubsystem::MarkMemberDirty(UGridSampleGrassComponent* Member)
{
	if (Members.Contains(Member))
	{
		DirtyMembers.Add(Member);
	}
}

UGridSampleGrassComponent* UGridSampleGrassFieldSubsystem::FindMemberField(const UGridSampleGrassComponent& Member)
{
	// Fields are built on the next tick, so without this BeginPlay would find none.
	if (!bUpdatingFields && (!DirtyMembers.IsEmpty() || !DirtyFields.IsEmpty()))
	{
		UpdateFields();
	}
	// Safe, the lookup only reads. The map keys just aren't const.
	const FMember* Entry = Members.Find(const_cast<UGridSampleGrassComponent*>(&Member));
	return Entry ? FindField(Entry->Key) : nullptr;
}

UGridSampleGrassComponent* UGridSampleGrassFieldSubsystem::FindField(const FFieldKey& Key) const
{
	const UGridSampleGrassPreset* Preset = Key.Preset.Get();
	for (const TPair<TObjectPtr<UGridSampleGrassComponent>, int32>& Pair : Fields)
	{
		if (Preset && Pair.Key && Pair.Key->Preset == Preset && Pair.Key->IsLandscapeHeightEnabled() == Key.bLandscape && Pair.Value == Key.Layer)
		{
			return Pair.Key;
		}
	}
	return nullptr;
}

void UGridSampleGrassFieldSubsystem::NotifyPresetChanged(UGridSampleGrassPreset* Preset)
{
	for (UGridSampleGrassFieldSubsystem* Subsystem : TObjectRange<UGridSampleGrassFieldSubsystem>())
	{
		// Recreated fields pick up every setting, materials included, and members resample their splines.
		Subsystem->DestroyFieldsWhere([Preset](const UGridSampleGrassComponent& Field) { return Field.Preset == Preset; });
		for (const TPair<TWeakObjectPtr<UGridSampleGrassComponent>, FMember>& Pair : Subsystem->Members)
		{
			const UGridSampleGrassComponent* Member = Pair.Key.Get();
			if (Member && Member->Preset == Preset)
			{
				Subsystem->DirtyMembers.Add(Pair.Key);
			}
		}
		Subsystem->UpdateFields();
	}
	// Unbounded grass keeps its own field, so re-register it to pick up the new settings.
	for (UGridSampleGrassComponent* Component : TObjectRange<UGridSampleGrassComponent>())
	{
		if (Component->Preset == Preset && Component->IsRegistered() && !Component->IsPresetMember() && !Component->IsChunkField())
		{
			Component->ReregisterComponent();
		}
	}
}

void UGridSampleGrassFieldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	WorldCleanupHandle = FWorldDelegates::OnWorldCleanup.AddUObject(this, &UGridSampleGrassFieldSubsystem::OnWorldCleanup);
}

void UGridSampleGrassFieldSubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldCleanup.Remove(WorldCleanupHandle);
	Clear();
	Super::Deinitialize();
}

void UGridSampleGrassFieldSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UpdateFields();
}

TStatId UGridSampleGrassFieldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGridSampleGrassFieldSubsystem, STATGROUP_Tickables);
}

bool UGridSampleGrassFieldSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// Include Blueprint editor previews, so grass Blueprints with a preset show their grass.
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE || WorldType == EWorldType::Editor || WorldType == EWorldType::EditorPreview;
}

void UGridSampleGrassFieldSubsystem::UpdateFields()
{
	UWorld* World = GetWorld();
	if (!World || World->IsCleanedUp())
	{
		return;
	}
	TGuardValue<bool> UpdatingGuard(bUpdatingFields, true);
	// A dedicated server in the editor never draws, same check as the grass component.
	const bool bCanRender = FApp::CanEverRender() && World->GetNetMode() != NM_DedicatedServer;

	for (auto It = Members.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			if (It.Value().Key.Preset.IsValid())
			{
				DirtyFields.Add(It.Value().Key);
			}
			It.RemoveCurrent();
		}
	}
	const double NowSeconds = FPlatformTime::Seconds();
	TOptional<bool> bWorldHasLandscape;
	if (!WaitingForLandscape.IsEmpty() && NowSeconds >= NextLandscapeCheckSeconds)
	{
		NextLandscapeCheckSeconds = NowSeconds + LandscapeRecheckSeconds;
		bWorldHasLandscape = (bool)TActorIterator<ALandscapeProxy>(World);
		if (*bWorldHasLandscape)
		{
			DirtyMembers.Append(WaitingForLandscape);
			WaitingForLandscape.Reset();
		}
	}
	for (const TWeakObjectPtr<UGridSampleGrassComponent>& WeakMember : DirtyMembers)
	{
		UGridSampleGrassComponent* Member = WeakMember.Get();
		FMember* Entry = Member ? Members.Find(WeakMember) : nullptr;
		if (!Entry)
		{
			continue;
		}
		if (Entry->Key.Preset.IsValid())
		{
			DirtyFields.Add(Entry->Key);
		}
		Entry->Key = FFieldKey();
		// Added back below if it still has no Landscape, so actors that stop needing one stop the scan.
		WaitingForLandscape.Remove(WeakMember);
		// A hidden grass actor's grass hides too.
		if (!bCanRender || !Member->IsRegistered() || !Member->IsPresetMember() || !Member->ShouldRender())
		{
			continue;
		}
		UGridSampleGrassPreset* Preset = Member->Preset;
		const bool bLandscape = Member->IsLandscapeHeightEnabled();
		EGridSampleGrassMemberIssue Issue = Preset->Tuning.GrassTypes.IsEmpty() ? EGridSampleGrassMemberIssue::NoGrassTypes : Member->BuildMemberOutline(Entry->Outline);
		if (Issue == EGridSampleGrassMemberIssue::None && bLandscape)
		{
			if (!bWorldHasLandscape.IsSet())
			{
				bWorldHasLandscape = (bool)TActorIterator<ALandscapeProxy>(World);
			}
			// Join anyway, so grass appears once the Landscape streams in.
			Issue = *bWorldHasLandscape ? EGridSampleGrassMemberIssue::None : EGridSampleGrassMemberIssue::NoLandscape;
			if (!*bWorldHasLandscape)
			{
				WaitingForLandscape.Add(WeakMember);
			}
		}
		Member->SetMemberIssue(Issue);
		if (Issue == EGridSampleGrassMemberIssue::None || Issue == EGridSampleGrassMemberIssue::NoLandscape)
		{
			Entry->Key = FFieldKey{ Preset, bLandscape };
			DirtyFields.Add(Entry->Key);
		}
	}
	DirtyMembers.Reset();

	// Landscape actors all follow the terrain, so only plane actors can stack.
	TSet<const UGridSampleGrassPreset*> RestackPresets;
	for (const FFieldKey& Key : DirtyFields)
	{
		if (!Key.bLandscape && Key.Preset.IsValid())
		{
			RestackPresets.Add(Key.Preset.Get());
		}
	}
	for (const UGridSampleGrassPreset* Preset : RestackPresets)
	{
		AssignLayers(*Preset);
	}

	for (const FFieldKey& Key : DirtyFields)
	{
		RebuildField(Key, NowSeconds);
	}
	DirtyFields.Reset();

	for (auto It = EmptySinceSeconds.CreateIterator(); It; ++It)
	{
		if (NowSeconds - It.Value() < FieldKeepAliveSeconds)
		{
			continue;
		}
		if (UGridSampleGrassComponent* Field = It.Key().Get())
		{
			Fields.Remove(Field);
			Field->DestroyComponent();
		}
		It.RemoveCurrent();
	}
}

void UGridSampleGrassFieldSubsystem::AssignLayers(const UGridSampleGrassPreset& Preset)
{
	float MaxBladeHeightCm = 0.0f;
	for (const FGridSampleGrassTypeDesc& Type : Preset.Tuning.GrassTypes)
	{
		MaxBladeHeightCm = FMath::Max3(MaxBladeHeightCm, Type.BladeHeightCm.X, Type.BladeHeightCm.Y);
	}
	TArray<FMember*> Stack;
	for (TPair<TWeakObjectPtr<UGridSampleGrassComponent>, FMember>& Pair : Members)
	{
		if (Pair.Value.Key.Preset == &Preset && !Pair.Value.Key.bLandscape)
		{
			Stack.Add(&Pair.Value);
		}
	}
	// Lowest bottom first, so the higher of two stacked actors moves up, even when one is a long ramp.
	Algo::Sort(Stack, [](const FMember* A, const FMember* B) { return A->Outline.BoundsCm.Min.Z != B->Outline.BoundsCm.Min.Z ? A->Outline.BoundsCm.Min.Z < B->Outline.BoundsCm.Min.Z : A->Outline.BoundsCm.Max.Z < B->Outline.BoundsCm.Max.Z; });
	for (int32 Index = 0; Index < Stack.Num(); ++Index)
	{
		FMember& Member = *Stack[Index];
		TArray<int32, TInlineAllocator<4>> LayersBelow;
		for (int32 Below = 0; Below < Index; ++Below)
		{
			if (AreStacked(Stack[Below]->Outline, Member.Outline, MaxBladeHeightCm))
			{
				LayersBelow.AddUnique(Stack[Below]->Key.Layer);
			}
		}
		int32 Layer = 0;
		while (LayersBelow.Contains(Layer))
		{
			++Layer;
		}
		if (Member.Key.Layer != Layer)
		{
			DirtyFields.Add(Member.Key);
			Member.Key.Layer = Layer;
			DirtyFields.Add(Member.Key);
		}
	}
}

void UGridSampleGrassFieldSubsystem::RebuildField(const FFieldKey& Key, double NowSeconds)
{
	UGridSampleGrassPreset* Preset = Key.Preset.Get();
	if (!Preset)
	{
		// A deleted preset can't be looked up by key anymore, so drop every field left without one.
		DestroyFieldsWhere([](const UGridSampleGrassComponent& Field) { return !IsValid(Field.Preset); });
		return;
	}
	FGridSampleGrassChunkShapes Shapes;
	// Members' exclusion splines cut the shared field, like props do.
	TArray<TObjectPtr<USplineComponent>> ExclusionSplines;
	for (const TPair<TWeakObjectPtr<UGridSampleGrassComponent>, FMember>& Pair : Members)
	{
		const UGridSampleGrassComponent* Member = Pair.Key.Get();
		if (!Member || Pair.Value.Key != Key)
		{
			continue;
		}
		if (Shapes.Planes.Num() >= (int32)FGridSampleGrassChunkShapes::NoChunk)
		{
			UE_CLOGF(!bWarnedChunkLimit, LogGridSampleGrass, Warning, "Grass preset '%ls' has more than %u grass actors in one world, the rest grow no grass.", *Preset->GetPathName(), FGridSampleGrassChunkShapes::NoChunk);
			bWarnedChunkLimit = true;
			break;
		}
		Pair.Value.Outline.AppendTo(Shapes);
		ExclusionSplines.Append(Member->ExclusionSplines);
	}

	if (UGridSampleGrassComponent* Field = FindField(Key))
	{
		if (Shapes.IsEmpty())
		{
			EmptySinceSeconds.FindOrAdd(Field, NowSeconds);
		}
		else
		{
			EmptySinceSeconds.Remove(Field);
		}
		if (Field->ExclusionSplines != ExclusionSplines)
		{
			Field->ExclusionSplines = MoveTemp(ExclusionSplines);
			GridSampleGrassExclusion::RequestMovementRebuild(GetWorld());
		}
		Field->SetChunkShapes(MoveTemp(Shapes));
		return;
	}
	if (Shapes.IsEmpty())
	{
		return;
	}
	// The name is what r.GridSampleGrass.DebugField matches.
	const FString FieldName = Preset->GetName() + (Key.bLandscape ? TEXT("_Landscape") : TEXT("")) + (Key.Layer > 0 ? FString::Printf(TEXT("_Layer%d"), Key.Layer) : FString());
	UGridSampleGrassComponent* Field = NewObject<UGridSampleGrassComponent>(this, MakeUniqueObjectName(this, UGridSampleGrassComponent::StaticClass(), FName(FieldName)), RF_Transient);
	Field->ExclusionSplines = MoveTemp(ExclusionSplines);
	Field->InitChunkField(*Preset, Key.bLandscape, MoveTemp(Shapes));
	Field->RegisterComponentWithWorld(GetWorld());
	Fields.Add(Field, Key.Layer);
}

void UGridSampleGrassFieldSubsystem::DestroyFieldsWhere(TFunctionRef<bool(const UGridSampleGrassComponent&)> Predicate)
{
	for (auto It = Fields.CreateIterator(); It; ++It)
	{
		UGridSampleGrassComponent* Field = It.Key();
		if (Field && Predicate(*Field))
		{
			EmptySinceSeconds.Remove(Field);
			It.RemoveCurrent();
			Field->DestroyComponent();
		}
	}
}

void UGridSampleGrassFieldSubsystem::Clear()
{
	DestroyFieldsWhere([](const UGridSampleGrassComponent&) { return true; });
	Fields.Reset();
	EmptySinceSeconds.Reset();
	WaitingForLandscape.Reset();
	Members.Reset();
	DirtyMembers.Reset();
	DirtyFields.Reset();
}

void UGridSampleGrassFieldSubsystem::OnWorldCleanup(UWorld* World, bool bSessionEnded, bool bCleanupResources)
{
	// Members re-register if the world is reused, and a cleaned-up world must not make new fields.
	if (World == GetWorld())
	{
		Clear();
	}
}
