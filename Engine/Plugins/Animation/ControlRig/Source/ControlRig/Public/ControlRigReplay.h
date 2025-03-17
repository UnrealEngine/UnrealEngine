// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Rigs/RigHierarchy.h"
#include "Rigs/RigHierarchyPose.h"
#include "Logging/TokenizedMessage.h"
#include "Tracks/SampleTrackContainer.h"

#include "ControlRigReplay.generated.h"

class UControlRigReplay;
class UControlRig;

USTRUCT(BlueprintType)
struct CONTROLRIG_API FControlRigReplayVariable
{
	GENERATED_USTRUCT_BODY()

	FControlRigReplayVariable()
	{
		Name = NAME_None;
		CPPType = NAME_None;
		Value = FString();
	}

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplayVariable")
	FName Name;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplayVariable")
	FName CPPType;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplayVariable")
	FString Value;
};

UENUM()
enum class EControlRigReplayPlaybackMode : uint8
{
	Live,
	ReplayInputs,
	GroundTruth,
	Max UMETA(Hidden),
};

USTRUCT()
struct CONTROLRIG_API FControlRigReplayTracks : public FSampleTrackHost
{
public:
	GENERATED_BODY()

	typedef TFunction<void(EMessageSeverity::Type,const FName&,const FString&)> TReportFunction;
	
	virtual ~FControlRigReplayTracks() override {}

	virtual bool Serialize(FArchive& InArchive) override;

	virtual void Reset() override;
	bool IsEmpty() const;

	void StoreRigVMEvent(const FName& InEvent);
	FName GetRigVMEvent(int32 InTimeIndex) const;
	void StoreInteraction(uint8 InInteractionMode, const TArray<FRigElementKey>& InElementsBeingInteracted);
	TTuple<uint8, TArray<FRigElementKey>> GetInteraction(int32 InTimeIndex) const;

	void StoreHierarchy(
		URigHierarchy* InHierarchy,
		const TArrayView<FRigElementKey>& InKeys = TArrayView<FRigElementKey>(),
		bool bStorePose = true,
		bool bStoreComponents = true,
		bool bStoreMetadata = true);
	bool RestoreHierarchy(
		int32 InTimeIndex,
		URigHierarchy* InHierarchy,
		const TArrayView<FRigElementKey>& InKeys = TArrayView<FRigElementKey>(),
		TReportFunction InReportFunction = nullptr,
		bool bRestorePose = true,
		bool bRestoreComponents = true,
		bool bRestoreMetadata = true) const;

	void StorePose(
		URigHierarchy* InHierarchy,
		const TArrayView<FRigElementKey>& InKeys = TArrayView<FRigElementKey>());
	bool RestorePose(
		int32 InTimeIndex,
		URigHierarchy* InHierarchy,
		const TArrayView<FRigElementKey>& InKeys = TArrayView<FRigElementKey>(),
		TReportFunction InReportFunction = nullptr) const;

	void StoreComponents(
		URigHierarchy* InHierarchy,
		const TArrayView<FRigComponentKey>& InKeys = TArrayView<FRigComponentKey>());
	bool RestoreComponents(
		int32 InTimeIndex,
		URigHierarchy* InHierarchy,
		const TArrayView<FRigComponentKey>& InKeys = TArrayView<FRigComponentKey>(),
		TReportFunction InReportFunction = nullptr) const;

	void StoreMetaData(
		URigHierarchy* InHierarchy,
		const TArrayView<FRigElementKey>& InKeys = TArrayView<FRigElementKey>());
	bool RestoreMetaData(
		int32 InTimeIndex,
		URigHierarchy* InHierarchy,
		const TArrayView<FRigElementKey>& InKeys = TArrayView<FRigElementKey>(),
		TReportFunction InReportFunction = nullptr) const;

	void StoreVariables(URigVMHost* InHost);
	bool RestoreVariables(int32 InTimeIndex, URigVMHost* InHost, TReportFunction InReportFunction = nullptr) const;

private:
	const FName& GetTrackName(const FRigElementKey& InElementKey) const;
	const FName& GetTrackName(const FRigComponentKey& InComponentKey) const;
	const FName& GetTrackName(const FRigElementKey& InElementKey, const FName& InMetadataName) const;
	const FName& GetTrackName(const FProperty* InProperty) const;
	static FSampleTrackBase::ETrackType GetTrackTypeFromMetadataType(ERigMetadataType InMetadataType);
	static ERigMetadataType GetMetadataTypeFromTrackType(FSampleTrackBase::ETrackType InTrackType);
	static FSampleTrackBase::ETrackType GetTrackTypeFromProperty(const FProperty* InProperty) ;

	const TArray<FRigElementKey> GetElementKeys() const;

	void StorePose(URigHierarchy* InHierarchy, FRigBaseElement* InElement);
	bool RestorePose(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, TReportFunction InReportFunction) const;

	void StoreComponents(URigHierarchy* InHierarchy, FRigBaseElement* InElement);
	bool RestoreComponents(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, TReportFunction InReportFunction) const;

	void StoreComponent(URigHierarchy* InHierarchy, FRigBaseComponent* InComponent);
	bool RestoreComponent(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseComponent* InComponent, TReportFunction InReportFunction) const;

	void StoreMetaData(URigHierarchy* InHierarchy, FRigBaseElement* InElement);
	bool RestoreMetaData(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, TReportFunction InReportFunction) const;
	const TArray<FName> GetMetadataNames(int32 InTimeIndex, FSampleTrackIndex& OutSampleTrackIndex, const FRigElementKey& InElementKey, TReportFunction InReportFunction = nullptr) const;

	void StoreMetaData(URigHierarchy* InHierarchy, FRigBaseElement* InElement, FRigBaseMetadata* InMetadata);
	bool RestoreMetaData(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, const FName& InMetadataName, TReportFunction InReportFunction) const;

	static bool ForEachElement(URigHierarchy* InHierarchy, const TArrayView<FRigElementKey>& InKeys, TFunction<void(FRigBaseElement*, bool&)> InFunction);
	static bool ForEachComponent(URigHierarchy* InHierarchy, const TArrayView<FRigComponentKey>& InKeys, TFunction<void(FRigBaseComponent*, bool&)> InFunction);

	static void FilterElementKeys(TArray<FRigElementKey>& InOutElementKeys);

	static inline FLazyName HierarchyTopologyHashName = FLazyName(TEXT("HierarchyTopologyHash"));
	static inline FLazyName HierarchyTopologyParentIndicesName = FLazyName(TEXT("HierarchyTopologyParentIndices"));
	mutable TMap<FRigElementKey, FName> ElementKeyToTrackName;
	mutable TMap<FRigComponentKey, FName> ComponentKeyToTrackName;
	mutable TMap<TTuple<FRigElementKey, FName>, FName> MetadataToTrackName;
	mutable TMap<FName, FName> PropertyNameToTrackName;
	mutable FSampleTrackIndex SampleTrackIndex;
	bool bIsInput = true;

	static inline const FLazyName RigVMEventName = FLazyName(TEXT("RigVMEvent"));
	static inline const FLazyName InteractionTypeName = FLazyName(TEXT("InteractionType"));
	static inline const FLazyName ElementsBeingInteractedName = FLazyName(TEXT("ElementsBeingInteracted"));
	static inline const FLazyName TopologyHashName = FLazyName(TEXT("TopologyHash"));
	static inline const FLazyName MetadataVersionName = FLazyName(TEXT("MetadataVersion"));
	static inline const FLazyName ElementKeysName = FLazyName(TEXT("ElementKeys"));
	static inline const FLazyName ParentIndicesName = FLazyName(TEXT("ParentIndices"));
	static inline const FLazyName VariableNamesName = FLazyName(TEXT("VariableNames"));

	friend class UControlRigReplay;
};

template<>
struct TStructOpsTypeTraits<FControlRigReplayTracks> : public TStructOpsTypeTraitsBase2<FControlRigReplayTracks>
{
	enum 
	{
		WithSerializer = true, // struct has a Serialize function for serializing its state to an FArchive.
		WithCopy = true, // struct can be copied via its copy assignment operator.
		WithIdentical = true, // struct can be compared via an Identical(const T* Other, uint32 PortFlags) function.
	};
};

UCLASS(BlueprintType)
class CONTROLRIG_API UControlRigReplay : public UObject
{
	GENERATED_BODY()

public:

	UControlRigReplay()
		: Tolerance(0.001)
		, bValidateHierarchyTopology(true)
		, bValidatePose(true)
		, bValidateMetadata(true)
		, bValidateVariables(true)
		, EnableTest(true)
		, TimeAtStartOfRecording(0.0)
		, TimeOfLastFrame(0.0)
		, DesiredRecordingDuration(-1.0)
	{
		InputTracks.bIsInput = true;
		OutputTracks.bIsInput = false;
	}

	virtual void BeginDestroy() override;

	virtual void Serialize(FArchive& Ar) override;

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	static UControlRigReplay* CreateNewAsset(FString InDesiredPackagePath, FString InBlueprintPathName, UClass* InAssetClass);

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual FVector2D GetTimeRange() const;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay", meta=(MultiLine=true))
   	FText Description;

	UPROPERTY(AssetRegistrySearchable, VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	FSoftObjectPath ControlRigObjectPath;

	UPROPERTY(AssetRegistrySearchable, VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	FSoftObjectPath PreviewSkeletalMeshObjectPath;

	UPROPERTY(EditAnywhere, Category = "ControlRigReplay")
	FControlRigReplayTracks InputTracks;

	UPROPERTY(EditAnywhere, Category = "ControlRigReplay")
	FControlRigReplayTracks OutputTracks;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	double Tolerance;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	bool bValidateHierarchyTopology;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	bool bValidatePose;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	bool bValidateMetadata;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	bool bValidateVariables;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	TArray<int32> FramesToSkip;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay", AssetRegistrySearchable)
	bool EnableTest;

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StartRecording(UControlRig* InControlRig);

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StopRecording();

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StartReplay(UControlRig* InControlRig, EControlRigReplayPlaybackMode InMode = EControlRigReplayPlaybackMode::ReplayInputs);

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StopReplay();

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool PauseReplay();

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual bool IsReplaying() const;

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual bool IsPaused() const;

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual bool IsRecording() const;

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	EControlRigReplayPlaybackMode GetPlaybackMode() const;

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	void SetPlaybackMode(EControlRigReplayPlaybackMode InMode);

	bool IsTestEnabled() const
	{
		return EnableTest;
	}

	virtual bool IsValidForTesting() const;
	virtual bool HasValidationErrors() const;
	virtual const TArray<FString>& GetValidationErrors() const;

	virtual bool PerformTest(UControlRig* InSubject, TFunction<void(EMessageSeverity::Type, const FString&)> InLogFunction) const;
	virtual bool ValidateExpectedResults(
		int32 InPlaybackTimeIndex,
		FSampleTrackIndex& OutSampleTrackIndex,
		UControlRig* InSubject,
		TFunction<void(EMessageSeverity::Type, const FString&)> InLogFunction) const;

protected:

	void ClearDelegates(UControlRig* InControlRig);

	void HandlePreconstructionForTest(UControlRig* InRig, const FName& InEventName) const;

	TWeakObjectPtr<UControlRig> ReplayControlRig;
	TWeakObjectPtr<UControlRig> RecordControlRig;
	FDelegateHandle PreConstructionHandle;
	FDelegateHandle PreEventHandle;
	FDelegateHandle PostEventHandle;
	double TimeAtStartOfRecording;
	double TimeOfLastFrame;
	double DesiredRecordingDuration;
	bool bStoreVariablesDuringPreEvent = false;
	bool bReplayPaused = false;
	EControlRigReplayPlaybackMode PlaybackMode = EControlRigReplayPlaybackMode::Live;
	mutable TArray<FString> LastValidationWarningsAndErrors;

	static const FText LiveStatus; 
	static const FText LiveStatusTooltip; 
	static const FText ReplayInputsStatus;
	static const FText ReplayInputsStatusTooltip;
	static const FText GroundTruthStatus;
	static const FText GroundTruthStatusTooltip;

	friend class FControlRigBaseEditor;
};