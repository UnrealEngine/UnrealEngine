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

	int32 AddTimeSample(float InTime);
	int32 AddTimeSampleFromDeltaTime(float InDeltaTime);
	void GetTimeIndex(float InTime, int32& InOutTimeIndex) const;
	const TArray<float>& GetTimeSamples() const;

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
	static FSampleTrackBase::ETrackType GetTrackTypeFromMetadata(ERigMetadataType InMetadataType);
	static FSampleTrackBase::ETrackType GetTrackTypeFromProperty(const FProperty* InProperty) ;

	void StorePose(URigHierarchy* InHierarchy, FRigBaseElement* InElement);
	bool RestorePose(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, TReportFunction InReportFunction) const;

	void StoreComponents(URigHierarchy* InHierarchy, FRigBaseElement* InElement);
	bool RestoreComponents(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, TReportFunction InReportFunction) const;

	void StoreComponent(URigHierarchy* InHierarchy, FRigBaseComponent* InComponent);
	bool RestoreComponent(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseComponent* InComponent, TReportFunction InReportFunction) const;

	void StoreMetaData(URigHierarchy* InHierarchy, FRigBaseElement* InElement);
	bool RestoreMetaData(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, TReportFunction InReportFunction) const;

	void StoreMetaData(URigHierarchy* InHierarchy, FRigBaseElement* InElement, FRigBaseMetadata* InMetadata);
	bool RestoreMetaData(int32 InTimeIndex, URigHierarchy* InHierarchy, FRigBaseElement* InElement, FRigBaseMetadata* InMetadata, TReportFunction InReportFunction) const;

	static bool ForEachElement(URigHierarchy* InHierarchy, const TArrayView<FRigElementKey>& InKeys, TFunction<void(FRigBaseElement*, bool&)> InFunction);
	static bool ForEachComponent(URigHierarchy* InHierarchy, const TArrayView<FRigComponentKey>& InKeys, TFunction<void(FRigBaseComponent*, bool&)> InFunction);

	static inline FLazyName HierarchyTopologyHashName = FLazyName(TEXT("HierarchyTopologyHash"));
	static inline FLazyName HierarchyTopologyParentIndicesName = FLazyName(TEXT("HierarchyTopologyParentIndices"));
	mutable TMap<FRigElementKey, FName> ElementKeyToTrackName;
	mutable TMap<FRigComponentKey, FName> ComponentKeyToTrackName;
	mutable TMap<TTuple<FRigElementKey, FName>, FName> MetadataToTrackName;
	mutable TMap<FName, FName> PropertyNameToTrackName;
	mutable FSampleTrackIndex SampleTrackIndex;
	TArray<int32> ParentIndices;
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
		, EnableTest(true)
		, TimeAtStartOfRecording(0.0)
		, TimeOfLastFrame(0.0)
		, DesiredRecordingDuration(0.0)
	{}

	virtual void BeginDestroy() override;

	virtual void Serialize(FArchive& Ar) override;

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	static UControlRigReplay* CreateNewAsset(FString InDesiredPackagePath, FString InBlueprintPathName, UClass* InAssetClass);

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual FVector2D GetTimeRange() const;

	UPROPERTY(AssetRegistrySearchable, VisibleAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	FSoftObjectPath ControlRigObjectPath;

	UPROPERTY(EditAnywhere, Category = "ControlRigReplay")
	FControlRigReplayTracks Tracks;
	
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	double Tolerance;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	TArray<int32> FramesToSkip;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay")
	TArray<FName> EventQueue;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "ControlRigReplay", AssetRegistrySearchable)
	bool EnableTest;

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StartRecording(UControlRig* InControlRig);

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StopRecording();

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StartReplay(UControlRig* InControlRig);

	UFUNCTION(BlueprintCallable, Category = "ControlRigReplay")
	virtual bool StopReplay();

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual bool IsReplaying() const;

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	virtual bool IsRecording() const;

	UFUNCTION(BlueprintPure, Category = "ControlRigReplay")
	EControlRigReplayPlaybackMode GetPlaybackMode() const;

	bool IsTestEnabled() const
	{
		return EnableTest;
	}

	virtual bool IsValidForTesting() const;

	virtual bool PerformTest(UControlRig* InSubject, TFunction<void(EMessageSeverity::Type, const FString&)> InLogFunction) const;

protected:

	void ClearDelegates(UControlRig* InControlRig);

	TWeakObjectPtr<UControlRig> ReplayControlRig;
	TWeakObjectPtr<UControlRig> RecordControlRig;
	FDelegateHandle PreConstructionHandle;
	FDelegateHandle PreEventHandle;
	FDelegateHandle PostEventHandle;
	double TimeAtStartOfRecording;
	double TimeOfLastFrame;
	double DesiredRecordingDuration;

	friend class FControlRigEditor;
};