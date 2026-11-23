// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "MediaOutput.h"
#include "MediaSource.h"
#include "Templates/SubclassOf.h"
#include "UObject/ObjectPtr.h"

#include "DisplayClusterConfiguratorScriptTypes.generated.h"

/** Severity of a finding returned by UDisplayClusterConfiguratorEditorSubsystem::ValidateConfig. */
UENUM(BlueprintType)
enum class EDisplayClusterConfigValidationSeverity : uint8
{
	Error,
	Warning,
	Info
};

/** One finding of UDisplayClusterConfiguratorEditorSubsystem::ValidateConfig. */
USTRUCT(BlueprintType)
struct DISPLAYCLUSTERCONFIGURATOR_API FDisplayClusterConfigValidationMessage
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "nDisplay")
	EDisplayClusterConfigValidationSeverity Severity = EDisplayClusterConfigValidationSeverity::Error;

	UPROPERTY(BlueprintReadOnly, Category = "nDisplay")
	FString Message;

	/** The config object or component the message is about; null when it isn't about one object. */
	UPROPERTY(BlueprintReadOnly, Category = "nDisplay")
	TObjectPtr<UObject> Object = nullptr;
};

/** Options for UDisplayClusterConfiguratorEditorSubsystem::ImportMPCDI. Component names are SCS component names of the asset. */
USTRUCT(BlueprintType)
struct DISPLAYCLUSTERCONFIGURATOR_API FDisplayClusterMPCDIImportOptions
{
	GENERATED_BODY()

	/** Component the generated screens are attached to; empty = the root component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	FString ParentComponentName;

	/** View point (camera) component the generated viewports use; empty = the default view point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	FString ViewPointComponentName;

	/** Origin component of the generated projection policies; empty = the root component. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	FString OriginComponentName;

	/** IPv4 address of the first generated node. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	FString FirstHostAddress = TEXT("127.0.0.1");

	/** Give each generated node the next IPv4 address after the previous node's; false = every node uses FirstHostAddress. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	bool bIncrementHostAddress = true;

	/** Also create stage geometry components that match the MPCDI screens. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	bool bCreateStageGeometry = true;
};

/** A region of an MPCDI file, as returned by UDisplayClusterConfiguratorEditorSubsystem::GetMPCDIRegions. */
USTRUCT(BlueprintType)
struct DISPLAYCLUSTERCONFIGURATOR_API FDisplayClusterMPCDIRegion
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "nDisplay")
	FString BufferId;

	UPROPERTY(BlueprintReadOnly, Category = "nDisplay")
	FString RegionId;

	/** In pixels. */
	UPROPERTY(BlueprintReadOnly, Category = "nDisplay")
	FIntPoint Resolution = FIntPoint::ZeroValue;

	/** Top-left corner, normalized 0-1 in the buffer. */
	UPROPERTY(BlueprintReadOnly, Category = "nDisplay")
	FVector2D Position = FVector2D::ZeroVector;

	/** Normalized 0-1 in the buffer. */
	UPROPERTY(BlueprintReadOnly, Category = "nDisplay")
	FVector2D Size = FVector2D::ZeroVector;
};

/** What UDisplayClusterConfiguratorEditorSubsystem::ConfigureMediaTiles splits into tiles. */
UENUM(BlueprintType)
enum class EDisplayClusterMediaTileTarget : uint8
{
	/** A cluster node's backbuffer. */
	NodeBackbuffer,
	/** An ICVFX camera's inner frustum. */
	ICVFXCamera
};

/** Input of UDisplayClusterConfiguratorEditorSubsystem::ConfigureMediaTiles (the "Configure Tiles" dialog). */
USTRUCT(BlueprintType)
struct DISPLAYCLUSTERCONFIGURATOR_API FDisplayClusterMediaTileSetup
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	EDisplayClusterMediaTileTarget Target = EDisplayClusterMediaTileTarget::ICVFXCamera;

	/** Node id for NodeBackbuffer, ICVFX camera component name for ICVFXCamera. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	FString TargetName;

	/** Tiles in X and Y, each 1-4; 1x1 is not allowed (use full-frame media). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	FIntPoint Layout = FIntPoint(2, 2);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	TSubclassOf<UMediaOutput> OutputClass;

	/** ICVFX only; null = no media input. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	TSubclassOf<UMediaSource> InputClass;

	/** Nodes that render and send tiles; tiles are distributed across them in order. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	TArray<FString> SendingNodeIds;

	/** ICVFX only: nodes that receive the tiles; empty = every node. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "nDisplay")
	TArray<FString> ReceivingNodeIds;
};
