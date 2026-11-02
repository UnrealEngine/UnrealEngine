// Copyright Epic Games, Inc. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "MLDeformerAsset.h"
#include "MLDeformerEditorModel.h"
#include "MLDeformerEditorToolkit.h"
#include "MLDeformerGeomCacheTrainingModel.h"
#include "MLDeformerModel.h"
#include "MLDeformerTestHelpers.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

namespace UE::MLDeformer::Tests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMLDeformerSamplingReaderBenchmark,
		"MLDeformer.Sampler.GeometryReader.SamplingBenchmark", EAutomationTestFlags::EditorContext | EAutomationTestFlags::PerfFilter);

	bool FMLDeformerSamplingReaderBenchmark::RunTest(const FString& Parameters)
	{
		FString AssetPath;
		if (!FParse::Value(FCommandLine::Get(), TEXT("MLDeformerSamplingAsset="), AssetPath))
		{
			AddError(TEXT("Specify MLDeformerSamplingAsset with a trainable geometry cache model asset."));
			return false;
		}
		TStrongObjectPtr<UMLDeformerAsset> SourceOwner(LoadObject<UMLDeformerAsset>(nullptr, *AssetPath));
		UMLDeformerAsset* SourceAsset = SourceOwner.Get();
		if (!SourceAsset)
		{
			AddError(TEXT("Failed to load the sampling asset."));
			return false;
		}
		TStrongObjectPtr<UMLDeformerAsset> AssetOwner(DuplicateObject<UMLDeformerAsset>(SourceAsset, GetTransientPackage()));
		UMLDeformerAsset* Asset = AssetOwner.Get();
		if (!Asset)
		{
			return false;
		}
		UMLDeformerModel* Model = Asset->GetModel();
		if (!Model)
		{
			return false;
		}
		Model->SetTrainingFrameLimit(1000);
		FMLDeformerScopedEditor ScopedEditor(Asset);
		FMLDeformerEditorToolkit* Editor = ScopedEditor.Get();
		if (!Editor)
		{
			return false;
		}
		FMLDeformerEditorModel* EditorModel = Editor->GetActiveModel();
		if (!EditorModel)
		{
			return false;
		}
		EditorModel->UpdateNumTrainingFrames();
		EditorModel->UpdateEditorInputInfo();
		if (!TestTrue(TEXT("Asset is ready for sampling"), Editor->IsTrainButtonEnabled()))
		{
			return false;
		}
		TStrongObjectPtr<UMLDeformerGeomCacheTrainingModel> TrainingOwner(NewObject<UMLDeformerGeomCacheTrainingModel>());
		UMLDeformerGeomCacheTrainingModel* TrainingModel = TrainingOwner.Get();
		if (!TrainingModel)
		{
			return false;
		}
		TrainingModel->Init(EditorModel);
		if (!TestTrue(TEXT("Sampling is bounded to 1000 frames"), TrainingModel->NumSamples() > 0 && TrainingModel->NumSamples() <= 1000))
		{
			return false;
		}
		IConsoleVariable* ReaderVariable = IConsoleManager::Get().FindConsoleVariable(TEXT("MLDeformer.UseGeometryCacheReader"));
		if (!ReaderVariable)
		{
			return false;
		}
		const bool bOriginalReader = ReaderVariable->GetBool();
		ON_SCOPE_EXIT
		{
			ReaderVariable->Set(bOriginalReader, ECVF_SetByCode);
		};
		FString Variant = TEXT("geometry_reader");
		FParse::Value(FCommandLine::Get(), TEXT("MLDeformerSamplingVariant="), Variant);
		FString OutputDirectory = FPaths::ProjectSavedDir() / TEXT("MLDeformerSampling") / FPaths::MakeValidFileName(Variant);
		FParse::Value(FCommandLine::Get(), TEXT("MLDeformerSamplingOutputDir="), OutputDirectory);
		IFileManager::Get().MakeDirectory(*OutputDirectory, true);
		const FString InputsPath = OutputDirectory / TEXT("inputs.bin");
		const FString OutputsPath = OutputDirectory / TEXT("outputs.bin");
		FString Timings = TEXT("variant,reader,repeat,samples,seconds\n");
		TArray<uint8> ReferenceInputs;
		TArray<uint8> ReferenceOutputs;
		TArray<uint8> ActualInputs;
		TArray<uint8> ActualOutputs;
		ReaderVariable->Set(false, ECVF_SetByCode);
		TrainingModel->ResetSampling();
		if (!TrainingModel->GenerateBasicInputsAndOutputBuffers(InputsPath, OutputsPath) ||
			!FFileHelper::LoadFileToArray(ReferenceInputs, *InputsPath) || !FFileHelper::LoadFileToArray(ReferenceOutputs, *OutputsPath))
		{
			AddError(TEXT("Failed to capture reference sampling buffers."));
			return false;
		}
		for (int32 Repeat = 0; Repeat < 5; ++Repeat)
		{
			for (int32 VariantOffset = 0; VariantOffset < 2; ++VariantOffset)
			{
				const bool bUseReader = (Repeat + VariantOffset) % 2 != 0;
				ReaderVariable->Set(bUseReader, ECVF_SetByCode);
				if (!TestEqual(TEXT("Reader selection took effect"), ReaderVariable->GetBool(), bUseReader))
				{
					return false;
				}
				TrainingModel->ResetSampling();
				const double StartTime = FPlatformTime::Seconds();
				const bool bSampled = TrainingModel->GenerateBasicInputsAndOutputBuffers(InputsPath, OutputsPath);
				const double Seconds = FPlatformTime::Seconds() - StartTime;
				Timings += FString::Printf(TEXT("%s,%d,%d,%d,%.9f\n"), *Variant, bUseReader ? 1 : 0, Repeat, TrainingModel->NumSamples(), Seconds);
				AddInfo(FString::Printf(TEXT("Sampling %s reader=%d repeat=%d: %.6f seconds"), *Variant, bUseReader ? 1 : 0, Repeat, Seconds));
				if (!bSampled || !FFileHelper::LoadFileToArray(ActualInputs, *InputsPath) || !FFileHelper::LoadFileToArray(ActualOutputs, *OutputsPath))
				{
					return false;
				}
				if (!TestTrue(TEXT("Sampled inputs are byte identical"), ActualInputs == ReferenceInputs) ||
					!TestTrue(TEXT("Sampled deltas are byte identical"), ActualOutputs == ReferenceOutputs))
				{
					return false;
				}
			}
		}
		return TestTrue(TEXT("Save sampling timings"), FFileHelper::SaveStringToFile(Timings, *(OutputDirectory / TEXT("timings.csv"))));
	}
}

#endif

