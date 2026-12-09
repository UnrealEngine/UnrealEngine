// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGSettings.h"

#include "Entity.h"

#include "PCGAddVerseStaticMeshComponents.generated.h"

/** Superseded by Spawn Static Mesh Entities. Hidden from the palette, and kept for the graphs that already use it. */
UCLASS(MinimalAPI, BlueprintType, Hidden, ClassGroup = (Procedural))
class UPCGAddVerseStaticMeshComponent : public UPCGSettings
{
	 GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("AddEntityStaticMeshes")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGAddVerseStaticMeshComponent", "NodeTitle", "Add Static Mesh Entities"); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spawner; }
#endif

	// Explicit: entity spawner, so it must not pick up the actor bit the Spawner type derives by default.
	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::GeneratesArtifacts | EPCGNodeCapabilities::AccessesEntities; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override { return UPCGSettings::DefaultPointInputPinProperties(); }
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return {}; }

	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	UPROPERTY(meta = (PCG_Overridable))
	TSoftObjectPtr<UObject> RootEntity; //@todo_pcg: Convert to TSoftObjectPtr<verse::entity> when possible. 

	/** Attribute containing the static mesh soft object path to spawn. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	FPCGAttributePropertyInputSelector StaticMeshSelector;

	/** Mutes warnings on empty class, which can be useful when some points might not have a valid class. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta = (PCG_Overridable))
	bool bMuteOnEmptyStaticMesh = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ComponentSettings, meta = (PCG_Overridable))
	bool bCollidable = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ComponentSettings, meta = (PCG_Overridable))
	bool bQueryable = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = ComponentSettings, meta = (PCG_Overridable))
	bool bVisible = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	bool bHiddenInGame = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	bool bCastShadow = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	bool bCastShadowAsTwoSided = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	bool bCastHiddenShadow = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	bool bAffectDynamicIndirectLighting = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	bool bAffectIndirectLightingWhileHidden = false;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	bool bReceivesDecals = true;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	int64 TranslucencySortPriority = 0;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = "ComponentSettings|EpicInternal", meta = (PCG_Overridable))
	bool bNeverDistanceCull = false;
};

class FPCGAddVerseStaticMeshComponentElement : public IPCGElement
{
protected:
	// Since this element creates components, it needs to run on the game thread and cannot be cached
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings* Settings) const override { return false; }
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	virtual bool SupportsBasePointDataInputs(FPCGContext* InContext) const override { return true; }
};