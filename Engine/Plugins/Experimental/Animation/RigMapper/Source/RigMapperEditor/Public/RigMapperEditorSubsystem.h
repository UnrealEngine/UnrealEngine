// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameRate.h"
#include "EditorSubsystem.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "RigMapper.h"
#include "RigMapperDefinition.h"

#include "RigMapperEditorSubsystem.generated.h"

class USkeletalMesh;
class UAnimSequence;
class ULevelSequence;
class UControlRig;
class UMovieSceneControlRigParameterSection;

/**
 * URigMapperEditorSubsystem
 * Subsystem to remap animation from/to all kinds of formats using the Rig Mapper API.
 */
UCLASS()
class RIGMAPPEREDITOR_API URigMapperEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

	using FPose = TMap<FString, float>;
	
	using FPoseValues = TArray<float>;

	using FSparseBakedCurves = TMap<FFrameTime, FPoseValues>;
	
public:
	/**
	 * Remap a CSV file using the given definitions, and optionally outputting separate files for each definition's output
	 * The following header is expected at the first line of the CSV file: curve_name, frame_number, value
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertCsv(const FFilePath& InputFile, const FFilePath& OutputFile, const TArray<URigMapperDefinition*>& Definitions, bool bOutputIntermediateCsvFiles = false);

	/**
	 * Import a CSV file to an existing anim sequence, remapping it using the given definitions
	 * The following header is expected at the first line of the CSV file: curve_name, frame_number, value
	 * The target sequence rate will be unchanged (see SetAnimSequenceRate if required)
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertCsvToAnimSequence(const FFilePath& InputFile, UAnimSequence* Target, const TArray<URigMapperDefinition*>& Definitions);

	/**
	 * Import a CSV file to a new anim sequence asset, remapping it using the given definitions
	 * The following header is expected at the first line of the CSV file: curve_name, frame_number, value
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static UAnimSequence* ConvertCsvToAnimSequenceNew(const FFilePath& InputFile, USkeletalMesh* TargetMesh, const TArray<URigMapperDefinition*>& Definitions, const FFrameRate& FrameRate, const FDirectoryPath& NewAssetPath, const FName NewAssetName);

	/**
	 * Import a CSV file to the given control rig section, remapping it using the given definitions
	 * The following header is expected at the first line of the CSV file: curve_name, frame_number, value
	 * Control Rig transform/vector2d/float channels are currently supported
	 * The target sequence rate will be unchanged
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertCsvToControlRigSection(const FFilePath& InputFile, UMovieSceneControlRigParameterSection* Target, const TArray<URigMapperDefinition*>& Definitions);

	/**
	 * Import a CSV file to a control rig section in a new Level Sqeuence, remapping it using the given definitions
	 * The following header is expected at the first line of the CSV file: curve_name, frame_number, value
	 * Control Rig transform/vector2d/float channels are currently supported
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static UMovieSceneControlRigParameterSection* ConvertCsvToControlRigSectionNew(const FFilePath& InputFile, USkeletalMesh* TargetMesh, const TArray<URigMapperDefinition*>& Definitions, const FFrameRate& FrameRate, const TSubclassOf<UControlRig>& ControlRigClass, const FDirectoryPath& NewAssetPath, const FName NewAssetName);

	/**
	 * Remap an anim sequence to another existing one, remapping it using the given definitions
	 * The target sequence rate will be unchanged (see SetAnimSequenceRate if required)
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertAnimSequence(const UAnimSequence* Source, UAnimSequence* Target, const TArray<URigMapperDefinition*>& Definitions);

	/**
	 * Remap an anim sequence to a new one, remapping it using the given definitions
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static UAnimSequence* ConvertAnimSequenceNew(const UAnimSequence* Source, USkeletalMesh* TargetMesh, const TArray<URigMapperDefinition*>& Definitions, const FDirectoryPath& NewAssetPath, const FName NewAssetName);

	/**
	 * Export a CSV file from an anim sequence, remapping it using the given definitions
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertAnimSequenceToCsv(const UAnimSequence* Source, const FFilePath& OutputFile, const TArray<URigMapperDefinition*>& Definitions, bool bOutputIntermediateCsvFiles = false);

	/**
	 * Convert an AnimSequence to an existing Control Rig section, remapping it using the given definitions
	 * Control Rig transform/vector2d/float channels are currently supported
	 * The target sequence rate will be unchanged
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertAnimSequenceToControlRigSection(const UAnimSequence* Source, UMovieSceneControlRigParameterSection* Target, const TArray<URigMapperDefinition*>& Definitions);

	/**
	 * Convert an AnimSequence to a Control Rig section in a new Level Sequence, remapping it using the given definitions
	 * Control Rig transform/vector2d/float channels are currently supported
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static UMovieSceneControlRigParameterSection* ConvertAnimSequenceToControlRigSectionNew(const UAnimSequence* Source, USkeletalMesh* TargetMesh, const TArray<URigMapperDefinition*>& Definitions, const TSubclassOf<UControlRig>& ControlRigClass, const FDirectoryPath& NewAssetPath, const FName NewAssetName);

	/**
	 * Convert a Control Rig section to another existing one, remapping it using the given definitions
	 * Control Rig transform/vector2d/float channels are currently supported
	 * The target sequence rate will be unchanged
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertControlRigSection(const UMovieSceneControlRigParameterSection* Source, UMovieSceneControlRigParameterSection* Target, const TArray<URigMapperDefinition*>& Definitions);

	/**
	 * Convert a Control Rig section to a section in a new Level Sequence, remapping it using the given definitions
	 * Control Rig transform/vector2d/float channels are currently supported
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static UMovieSceneControlRigParameterSection* ConvertControlRigSectionNew(const UMovieSceneControlRigParameterSection* Source, USkeletalMesh* TargetMesh, const TArray<URigMapperDefinition*>& Definitions, const TSubclassOf<UControlRig>& ControlRigClass, const FDirectoryPath& NewAssetPath, const FName NewAssetName);

	/**
	 * Export a CSV file from a Control Rig Section, remapping it using the given definitions
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertControlRigSectionToCsv(const UMovieSceneControlRigParameterSection* Source, const FFilePath& OutputFile, const TArray<URigMapperDefinition*>& Definitions, bool bOutputIntermediateCsvFiles = false);

	/**
	 * Convert a Control Rig section to an existing AnimSequence, remapping it using the given definitions
	 * The target sequence rate will be unchanged
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertControlRigSectionToAnimSequence(const UMovieSceneControlRigParameterSection* Source, UAnimSequence* Target, const TArray<URigMapperDefinition*>& Definitions);

	/**
	 * Convert a Control Rig section to a new AnimSequence asset, remapping it using the given definitions
	 */
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static bool ConvertControlRigSectionToAnimSequenceNew(const UMovieSceneControlRigParameterSection* Source, USkeletalMesh* TargetMesh, const TArray<URigMapperDefinition*>& Definitions, const FDirectoryPath& NewAssetPath, const FName NewAssetName);
	
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static ULevelSequence* GetSequenceFromSection(const UMovieSceneControlRigParameterSection* Section);

	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static TArray<UMovieSceneControlRigParameterSection*> GetSectionsFromSequence(ULevelSequence* Sequence);
	
	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static FFrameRate GetAnimSequenceRate(const UAnimSequence* AnimSequence);

	UFUNCTION(BlueprintCallable, Category = "Editor Scripting|Animation|Rig Mapper")
	static void SetAnimSequenceRate(UAnimSequence* AnimSequence, FFrameRate FrameRate, bool bSetImportProperties);
	
private:
	static bool ConvertCurveValuesToCsv(TArray<FString>& CurveNames, const TArray<FFrameTime>& FrameTimes, TArray<FPoseValues>& CurveValuesPerFrame, const FFilePath& OutputFile, const TArray<URigMapperDefinition*>& Definitions, bool bOutputIntermediateCsvFiles);

	static bool WriteCurveValuesToCsv(const FFilePath& OutputFile, const TArray<FString>& CurveNames, const TArray<FFrameTime>& FrameTimes, const TArray<FPoseValues>& CurveValuesPerFrame);
	
	static bool LoadCurveValuesFromCsv(const FFilePath& InputFile, TArray<FString>& CurveNames, TArray<FFrameTime>& FrameTimes, TArray<FPoseValues>& CurveValuesPerFrame);
	
	static bool ConvertCurveValuesToAnimSequence(TArray<FString>& CurveNames, const TArray<FFrameTime>& FrameTimes, TArray<FPoseValues>& CurveValuesPerFrame, UAnimSequence* Target, const TArray<URigMapperDefinition*>& Definitions);

	static bool AddCurveValuesToAnimSequence(UAnimSequence* Target, const TArray<FString>& CurveNames, const TArray<FFrameTime>& FrameTimes, const TArray<FPoseValues>& CurveValuesPerFrame);

	static bool LoadCurveValuesFromAnimSequence(const UAnimSequence* Source, TArray<FString>& CurveNames, TArray<FFrameTime>& FrameTimes, TArray<FPoseValues>& CurveValuesPerFrame);
	
	static bool ConvertCurveValuesToControlRigSection(TArray<FString>& CurveNames, const TArray<FFrameTime>& FrameTimes, TArray<FPoseValues>& CurveValuesPerFrame, UMovieSceneControlRigParameterSection* Target, const TArray<URigMapperDefinition*>& Definitions);
	
	static bool AddCurveValuesToControlRigSection(UMovieSceneControlRigParameterSection* Target, const TArray<FString>& CurveNames, const TArray<FFrameTime>& FrameTimes, const TArray<FPoseValues>& CurveValuesPerFrame);

	static bool LoadCurveValuesFromControlRigSection(const UMovieSceneControlRigParameterSection* Source, TArray<FString>& CurveNames, TArray<FFrameTime>& FrameTimes, TArray<FPoseValues>& CurveValuesPerFrame, const TArray<FString>& InputNames);
	
	static bool InitializeRigMapping(const TArray<URigMapperDefinition*>& Definitions, TArray<TSharedPtr<FacialRigMapping::FRigMapper>>& RigMappers);

	static void EvaluateRigMapping(TArray<FString>& CurveNames, const TArray<FFrameTime>& FrameTimes, TArray<FPoseValues>& CurveValuesPerFrame, const TSharedPtr<FacialRigMapping::FRigMapper>& RigMapper);

	static bool BakeSparseKeys(const TArray<FPose>& Poses, const TArray<FString>& CurveNames, TArray<FFrameTime>& FrameTimes, TArray<FPoseValues>& CurveValuesPerFrame);

	static void SparseBakeCurve(const FString& CurveName, int32 CurveIndex, float CurveValue, TArray<FPoseValues>& CurveValuesPerFrame, const TArray<FFrameTime>& FrameTimesInOrder, int32 FrameIndex, const TArray<FPose>& Poses, const TArray<FFrameTime>& FrameTimes, const int32 ActualFrameIndex);
};
