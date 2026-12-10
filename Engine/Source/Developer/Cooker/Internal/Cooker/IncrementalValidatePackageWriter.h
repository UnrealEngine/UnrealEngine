// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Cooker/DiffPackageWriter.h"

#define UE_API COOKER_API

class FIncrementalValidateMPCollector; 
namespace UE::Cook { struct FWorkerId; }

/**
 * A CookedPackageWriter that diffs the cook results of incrementally-unmodified packages between their last cook
 * results and the current cook.
 */
class FIncrementalValidatePackageWriter : public FDiffPackageWriter
{
public:
	using Super = FDiffPackageWriter;
	enum class EPhase
	{
		AllInOnePhase,
		Phase1,
		Phase2,
	};
	UE_API FIncrementalValidatePackageWriter(UE::Cook::FCookDirector& InCooker, TUniquePtr<ICookedPackageWriter>&& InInner,
		EPhase InPhase, const FString& ResolvedMetadataPath,
		UE::Cook::FDeterminismManager* InDeterminismManager, const ITargetPlatform* InTargetPlatform,
		EReportingMode ReportMode = EReportingMode::NoPackageSummary);

	// IPackageWriter
	UE_API virtual void BeginPackage(const FBeginPackageInfo& Info) override;
	UE_API virtual void CommitPackage(FCommitPackageInfo&& Info) override;
	UE_API virtual void WritePackageData(const FPackageInfo& Info, FLargeMemoryWriter& ExportsArchive,
		const TArray<FFileRegion>& FileRegions) override;
	UE_API virtual void WriteBulkData(const FBulkDataInfo& Info, const FIoBuffer& BulkData,
		const TArray<FFileRegion>& FileRegions) override;
	UE_API virtual void WriteBulkDataPayloadInfo(FName PackageName, FBulkDataPayloadInfo&& PayloadInfo) override;
	UE_API virtual void WriteAdditionalFile(const FAdditionalFileInfo& Info, const FIoBuffer& FileData) override;
	UE_API virtual void WriteLinkerAdditionalData(const FLinkerAdditionalDataInfo& Info, const FIoBuffer& Data,
		const TArray<FFileRegion>& FileRegions) override;
	UE_API virtual void WritePackageTrailer(const FPackageTrailerInfo& Info, const FIoBuffer& Data) override;
	UE_API virtual int64 GetExportsFooterSize() override;
	UE_API virtual TUniquePtr<FLargeMemoryWriter> CreateLinkerArchive(FName PackageName, UObject* Asset, uint16 MultiOutputIndex) override;
	UE_API virtual TUniquePtr<FLargeMemoryWriter> CreateLinkerExportsArchive(FName PackageName, UObject* Asset, uint16 MultiOutputIndex) override;
	UE_API virtual bool IsPreSaveCompleted() const override;

	// ICookedPackageWriter
	UE_API virtual FCookCapabilities GetCookCapabilities() const override;
	UE_API virtual bool SetPackageShaderMapHashes(FName PackageName, TArray<FShaderHash>&& Hashes) override;
	UE_API virtual void Initialize(const FCookInfo& CookInfo) override;
	UE_API virtual void UpdatePackageModifiedStatus(FUpdatePackageModifiedStatusContext& Context) override;
	UE_API virtual void BeginCook(const FCookInfo& Info) override;
	UE_API virtual void EndCook(const FCookInfo& Info) override;
	UE_API virtual void UpdateSaveArguments(FSavePackageArgs& SaveArgs) override;
	UE_API virtual bool IsAnotherSaveNeeded(FSavePackageResultStruct& PreviousResult, FSavePackageArgs& SaveArgs) override;

	// FIncrementalValidatePackageWriter-specific public functions
	bool IsReadOnly() const;

protected:
	enum class ESaveAction : uint8
	{
		CheckForDiffs,
		SaveToInner,
		IgnoreResults,
	};

	enum class EPackageStatus : uint8
	{
		NotYetProcessed,
		DeclaredUnmodified_ConfirmedUnmodified,
		DeclaredUnmodified_FoundModified_IndeterminismOrFalsePositive,
		DeclaredUnmodified_FoundModified_Indeterminism,
		DeclaredUnmodified_FoundModified_FalsePositive,
		DeclaredUnmodified_FoundModified_OnIgnoreList,
		DeclaredUnmodified_NotYetProcessed,
		DeclaredModified_WillNotVerify_NotCooked,
		DeclaredModified_WillNotVerify_Cooked,
		Count
	};

	struct FMessage
	{
		FString Text;
		ELogVerbosity::Type Verbosity;
	};
	friend FArchive& operator<<(FArchive& Ar, FMessage& Message);

	struct FStatusCounts
	{
		FStatusCounts()
		{
			Data = MakeUniformStaticArray<uint32, (uint32)EPackageStatus::Count>(0);
		}

		uint32& operator[](EPackageStatus PackageStatus) 
		{ 
			return Data[(uint32)PackageStatus]; 
		}

	private:
		TStaticArray<uint32, (uint32)EPackageStatus::Count> Data;
	};

	struct FPackageStatusInfo
	{
		FTopLevelAssetPath AssetClass;
		EPackageStatus Status;
	};

protected:
	UE_API virtual void OnDiffWriterMessage(ELogVerbosity::Type Verbosity, FStringView Message) override;
	void LogIncrementalDifferences();
	void Save();
	void Load();
	void Serialize(FArchive& Ar);
	FString GetIncrementalValidatePath() const;
	EPackageStatus GetPackageStatus(FName PackageName) const;
	UE_API void SetPackageStatus(FName PackageName, EPackageStatus NewStatus);
	FStatusCounts CountPackagesByStatus();
	TMap<FTopLevelAssetPath, TArray<FName>> GetClassStatusSummary(EPackageStatus PackageStatus);
	bool IsAnotherSaveNeededInternal(FSavePackageResultStruct& PreviousResult, FSavePackageArgs& SaveArgs);
	void MarkPackageCompletedOnCoordinator(FName PackageName, UE::Cook::FWorkerId WorkerId);

protected:
	TMap<FName, FPackageStatusInfo> PackageStatusMap;
	TMap<FName, TArray<FMessage>> PackageMessageMap;
	TMap<EPackageStatus, int32> TotalStatusCounts; // Only populated on coordinator
	TMap<FTopLevelAssetPath, TMap<EPackageStatus, TArray<FName>>> ClassStatusSummary; // Only populated on coordinator
	TSet<FName> PackageIgnoreList;
	FString MetadataPath;
	int32 LoggingSoftMaximum = -1;
	EPhase Phase = EPhase::AllInOnePhase;
	ESaveAction SaveAction = ESaveAction::IgnoreResults;
	bool bPackageFirstPass = false;
	bool bReadOnly = true;

	friend class FIncrementalValidateMPCollector;
	friend FCbWriter& operator<<(FCbWriter& Writer, const FMessage& Message);
	friend bool LoadFromCompactBinary(FCbFieldView Field, FMessage& Path);
	friend FCbWriter& operator<<(FCbWriter& Writer, EPackageStatus Status);
	friend bool LoadFromCompactBinary(FCbFieldView Field, EPackageStatus& Status);
	friend FArchive& operator<<(FArchive& Writer, FPackageStatusInfo& Info);
	friend FCbWriter& operator<<(FCbWriter& Writer, const FPackageStatusInfo& Info);
	friend bool LoadFromCompactBinary(FCbFieldView Field, FPackageStatusInfo& Info);
};

#undef UE_API
