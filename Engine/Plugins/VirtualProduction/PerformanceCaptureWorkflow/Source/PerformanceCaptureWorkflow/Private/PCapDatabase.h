// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CapturePerformer.h"
#include "CaptureCharacter.h"
#include "LevelSequence.h"
#include "LiveLinkTypes.h"
#include "PCapDataTable.h"
#include "Engine/DataTable.h"
#include "Engine/DataAsset.h"
#include "Misc/DateTime.h"
#include "UObject/ConstructorHelpers.h"
#include "PCapDatabase.generated.h"

class UPCapPropDataAsset;
class UPCapCharacterDataAsset;
class UPCapPerformerDataAsset;
class UPCapSessionTemplate;
class UPCapDataTable;
class ULevelSequence;
class UIKRigDefinition;
class UIKRetargeter;
class ULiveLinkInstance;
class UDataLayerAsset;
class USkeletalMesh;

/// Database structs ///

USTRUCT()
struct FPCapRecordBase : public FTableRowBase
{
	GENERATED_BODY()

	FPCapRecordBase();
	virtual ~FPCapRecordBase() override;

	//Only called when you import or re-import data. TODO Make sure the UIDs are not overwritten

	virtual void OnDataTableChanged(const UDataTable* InDataTable, const FName InRowName) override;

	virtual void OnPostDataImport(const UDataTable* InDataTable, const FName InRowName, TArray<FString>& OutCollectedImportProblems) override;
	
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture", meta=(IgnoreForMemberInitializationTest))
	FGuid UID;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture")
	bool bIsArchived = false;
	
};

USTRUCT(BlueprintType)
struct FPCapProductionRecord : public FPCapRecordBase
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Production")
	FName ProductionName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Production")
	FString ProductionNotes;
};

UENUM(BlueprintType)
enum class EPCapTakeStatus : uint8
{
	ThumbsUp,
	ThumbsDown,
	Neutral
};

USTRUCT(BlueprintType)
struct FPCapTakeRecord : public FPCapRecordBase
{
	GENERATED_BODY()
	
public:

	/** Temporary Flag. Transient, so will not be saved */
	UPROPERTY(Transient, BlueprintReadWrite, Category="Flag")
	bool bFlag = false;
	
	/** The level sequence recorded */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	TSoftObjectPtr<ULevelSequence> RecordedTake;
	
	/** Seconds Duration */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	float TakeDurationSeconds = 0;

	/** Recorded Framerate*/
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	FFrameRate Framerate = FFrameRate(30, 1);
	
	/** HHMMSSFF Duration*/
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	FTimecode TakeDurationTimecode;

	/** Start Timecode*/
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	FTimecode StartTimecode;

	/** End Timecode*/
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	FTimecode EndTimecode;

	/** Transform of the stage root when this recording was made */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	FTransform MocapStageRootTransform;

	/** Status of Take - Thumbs Up, Thumbs Down or None */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	EPCapTakeStatus TakeStatus = EPCapTakeStatus::Neutral;

	/** 5-Star Rating */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Take", meta=(ClampMin=0, ClampMax=5))
	int32 Rating = 0;
	
	/** Does this recording LiveLinkSource tracks */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	bool bContainsLiveLinkSources = false;

	/** Has this take been processed for plotting */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	bool bLiveLinkPlotted = false;
	
	/** Has the animation recorded for this take been replaced with an external asset import.
	 * This option will be positive if you use the import and upgrade workflow
	 * bringing fbx recordings from your motion capture software in and
	 * replacing the live recording.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	bool bExternallyReplaced = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Take")
	FGuid SessionUID;
};

USTRUCT(BlueprintType)
struct FPCapSessionRecord : public FPCapRecordBase
{
	GENERATED_BODY()
	
public:
	
	/**Name for this session*/
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	FName SessionName;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	FDateTime SessionDateTime;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	FString SessionNotes;

	/**ID of Production this Session belongs to */
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	FName ProductionName;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	FGuid ProductionUID;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session", meta = (DisplayName = "Session OutputName"))
	FString SessionOutputName;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session", meta = (DisplayName = "Session Folder", ContentDir))
	FString SessionPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite , Category="Performance Capture Session", meta = (DisplayName = "Performer Folder", ContentDir))
	FString PerformerPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session", meta = (DisplayName = "Character Folder", ContentDir))
	FString CharacterPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session", meta = (DisplayName = "Takes Folder", ContentDir))
	FString TakesPath;
	
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session", meta = (DisplayName = "Prop Folder", ContentDir))
	FString PropPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session", meta = (DisplayName = "Scene Folder", ContentDir))
	FString ScenePath;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session", meta = (DisplayName = "Common Folder", ContentDir))
	FString CommonPath;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session", meta = (DisplayName = "Additional Folders", ContentDir))
	TArray<FString> AdditionalFolders;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	TSoftObjectPtr<UDataTable> TakesDataTable;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	TArray<TSoftObjectPtr<UPCapPerformerDataAsset>> Performers;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	TArray<TSoftObjectPtr<UPCapCharacterDataAsset>> Characters;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	TArray<TSoftObjectPtr<UPCapPropDataAsset>> Props;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	TSoftObjectPtr<UPCapSessionTemplate> SessionTemplate;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	bool bIsWorldPartition = false;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	TSoftObjectPtr<UWorld> SubLevel;

	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Session")
	TSoftObjectPtr<UDataLayerAsset> SessionDataLayer;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Session", meta = (RequiredAssetDataTags = "RowStructure=/Script/PerformanceCaptureWorkflow.PCapSlateRecord"))
	TSoftObjectPtr<UPCapDataTable> SessionSlateTable;
};

UENUM(BlueprintType)
enum class EPCapSlateStatus : uint8
{
	Incomplete	UMETA(Tooltip="Slate is incomplete"),
	Complete	UMETA(Tooltip="Slate is marked complete"),
	Skip		UMETA(Tooltip="Slate is marked to skip")
};

USTRUCT(BlueprintType)
struct FPCapSlateRecord : public FPCapRecordBase
{                                                                                                                                                                                                                                                                                                                                                                                                                                 
	GENERATED_BODY()

	//*Name of slate*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Slate", meta=(DisplayName="Slate"))
	FString Slate;
	
	//*Note on slate. This will be passed to Take Recorder*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Slate", meta=(DisplayName="Note", MultiLine=true))
	FString SlateNote;

	//*Status of Slate*/
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Performance Capture Slate", meta=(DisplayName="Status"))
	EPCapSlateStatus SlateStatus = EPCapSlateStatus::Incomplete;

	//*UID of the session this Slate is used in*/
	UPROPERTY(VisibleAnywhere, BlueprintReadWrite, Category="Performance Capture Slate")
	FGuid SessionUID;
};

///// End Database Structs //////////

/////////////////////////////////////
/// Begin Data Asset Definitions/////
/////////////////////////////////////

/// Data Assets are for saving collections of assets that should/need to be gathered together

/** Performance Capture DataAsset. Contains references to assets used for Performance Capture Workflows*/
UCLASS(Abstract, MinimalAPI)
class UPCapDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()
	
public:
	/** Constructor*/
	UPCapDataAsset();

	void CreateGuid();

	virtual void PostDuplicate(EDuplicateMode::Type DuplicateMode) override;

	UFUNCTION(BlueprintGetter, Category="Performance Capture|Admin")
	FGuid GetAssetUID() const {return AssetUID;}

private:

	/** Guid for disambiguating actors spawned by the data assets*/
	UPROPERTY(BlueprintGetter="GetAssetUID", Category="Performance Capture|Admin", meta=(IgnoreForMemberInitializationTest))
	FGuid AssetUID;
};

/** Mocap Performer DataAsset */
UCLASS(Blueprintable, BlueprintType)
class UPCapPerformerDataAsset : public UPCapDataAsset
{
	GENERATED_BODY()

public:
	/** Constructor*/
	UPCapPerformerDataAsset();

	/** LiveLink Subject for the body of this Performer */
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category="Performance Capture Performer")
	FName PerformerName;
	
	/** LiveLink Subject for this Performer */
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category="Performance Capture Performer")
	FLiveLinkSubjectName LiveLinkSubject;
	
	/** Performer Actor class to use for this performer */
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, NoClear, Category="Performance Capture Performer")
	TSoftClassPtr<ACapturePerformer> PerformerActorClass;
	
	/** Color for this performer */
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category="Performance Capture Performer")
	FLinearColor PerformerColor;
	
	/** Performer Base Skeleton */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Performer")
	TSoftObjectPtr<USkeletalMesh> BaseSkeletalMesh;
	
	/** Performer Mesh. This must be created in a T or A Pose performer from a LiveLink pose*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Performer")
	TSoftObjectPtr<USkeletalMesh> PerformerProportionedMesh;

	/** Performer IKRig */
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category="Performance Capture Performer")
	TSoftObjectPtr<UIKRigDefinition> IKRig;
};

/** Mocap Character Data asset */
UCLASS(Blueprintable, BlueprintType)
class UPCapCharacterDataAsset : public UPCapDataAsset
{
	GENERATED_BODY()
	
public:

	/** Capture Character Constructor */
	UPCapCharacterDataAsset();

	/** Capture Character Name */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Character", meta=(Tooltip="Optional Name for Character. If blank DataAsset name will be used"))
	FName CharacterName;

	/** Source Performer Asset for this Character */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Character")
	TSoftObjectPtr<UPCapPerformerDataAsset> SourcePerformerAsset;

	/** Character actor Class */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Character")
	TSoftClassPtr<ACaptureCharacter>  CaptureCharacterClass;

	/** Main Skeletal Mesh Asset. This will be the root component of any characters spawned. A character will not be spawned if this asset reference is null or not valid */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Character")
	TSoftObjectPtr<USkeletalMesh> SkeletalMesh;
	
	/** IKRig Asset */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Character")
	TSoftObjectPtr<UIKRigDefinition> IKRig;

	/** Retarget Asset */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Character")
	TSoftObjectPtr<UIKRetargeter> Retargeter;

	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Character", meta=(DisplayName="Additional Meshes", ToolTip="Additional meshes that will be added as child components"))
	TArray<TSoftObjectPtr<USkeletalMesh>> AdditionalMeshes;
};

/**  Prop DataAsset*/
UCLASS(Blueprintable, BlueprintType)
class UPCapPropDataAsset : public UPCapDataAsset
{
	GENERATED_BODY()
	
public:
	/** Prop DataAsset Constructor */
	UPCapPropDataAsset();
	
	/** Prop Name*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Prop", meta=(Tooltip="Optional Name for Prop. If blank LiveLinkSubject name will be used"))
	FName PropName;
	
	/** Prop's LiveLinkSubject */
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category="Performance Capture Prop")
	FLiveLinkSubjectName LiveLinkSubject;

	/** Static Mesh Offset Transform **/
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category="Performance Capture Prop")
	FTransform PropOffsetTransform;
	
	/** Prop Static - if this is left blank the mocap static mesh will be used*/
	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category="Performance Capture Prop", meta=(DisplayName="Static Mesh", EditCondition="bCanSetStaticMesh", HideEditConditionToggle))
	TSoftObjectPtr<UStaticMesh> PropStaticMesh;
	
	/** Prop SkelMesh - if this is left blank the mocap static mesh will be used*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Prop", meta=(DisplayName="Skeletal Mesh", EditCondition="bCanSetSkeletalMesh", HideEditConditionToggle))
	TSoftObjectPtr<USkeletalMesh> PropSkeletalMesh;

	/** Custom Class - if you want your prop to be created from a custom BP actor, set the class here*/
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category="Performance Capture Prop", meta=(DisplayName="Custom Prop Class", EditCondition="bCanSetCustomPropClass", HideEditConditionToggle))
	TSoftClassPtr<AActor> CustomPropClass;

	UPROPERTY(BlueprintReadWrite, EditDefaultsOnly, Category="Performance Capture Prop", meta=(Tooltip="Choose True for props you want to hide in 'Game' view e.g. Proxies or integrators"))
	bool bHiddenInGame = false;

	UPROPERTY(EditDefaultsOnly, Transient, Category="Performance Capture Prop", AdvancedDisplay, meta=(DisplayName="Reset Read-only Options", Tooltip="Reset all mesh options (removes read-only status on fields)"))
	bool bClearEditConditions = false;

	//~ UObject interface
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	virtual void PostLoad() override;
#endif
	//~ End UObject interface

private:

	UPROPERTY()
	bool bCanSetStaticMesh = true;
	UPROPERTY()
	bool bCanSetSkeletalMesh = true;
	UPROPERTY()
	bool bCanSetCustomPropClass =true;

	void ValidateEditConditions();
};

#if WITH_EDITOR
UCLASS(Blueprintable, Abstract, meta = (ShowWorldContextPin))
class UPerformanceCaptureDatabaseHelper : public UObject
{
	GENERATED_BODY()

public:

	UFUNCTION(BlueprintImplementableEvent)
	void CreateRecord();

	UFUNCTION(BlueprintImplementableEvent)
	void DeleteRecord();
};

#endif
