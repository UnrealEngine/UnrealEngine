// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PCGSettings.h"

#include "Entity.h"

#include "PCGCreateVerseEntity.generated.h"

UCLASS(MinimalAPI, BlueprintType, ClassGroup = (Procedural))
class UPCGCreateVerseEntity : public UPCGSettings
{
	GENERATED_BODY()

public:
	//~Begin UPCGSettings interface
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return FName(TEXT("CreateTargetEntity")); }
	virtual FText GetDefaultNodeTitle() const override { return NSLOCTEXT("PCGCreateTargetEntity", "NodeTitle", "Create Target Entity"); }
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spawner; }
#endif

	// Explicit: entity spawner, so it must not pick up the actor bit the Spawner type derives by default.
	virtual EPCGNodeCapabilities GetNodeCapabilities() const override { return EPCGNodeCapabilities::GeneratesArtifacts | EPCGNodeCapabilities::AccessesEntities; }

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;

	virtual FPCGElementPtr CreateElement() const override;
	//~End UPCGSettings interface

public:
	UPROPERTY(meta=(PCG_Overridable))
	TSoftObjectPtr<UObject> RootEntity; //@todo_pcg: Convert to TSoftObjectPtr<verse::entity> when possible

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Settings, meta=(PCG_Overridable, AllowedClasses = "/EntityFramework/_Verse/VNI/Entity.entity"))
	TSoftClassPtr<UObject> EntityClass; //@todo_pcg: Convert to TSoftClassPtr<verse::entity> when possible

	/** Label of the entity that will be created. */
	UPROPERTY(meta = (PCG_Overridable))
	FString EntityLabel;

	/** Transform of the entity that will be created. */
	UPROPERTY(meta = (PCG_Overridable))
	FTransform EntityPivot;
};

class FPCGCreateVerseEntityElement : public IPCGElement
{
protected:
	// Since this element creates an entity, it needs to run on the game thread and cannot be cached
	virtual bool CanExecuteOnlyOnMainThread(FPCGContext* Context) const override { return true; }
	virtual bool IsCacheable(const UPCGSettings* Settings) const override { return false; }
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};