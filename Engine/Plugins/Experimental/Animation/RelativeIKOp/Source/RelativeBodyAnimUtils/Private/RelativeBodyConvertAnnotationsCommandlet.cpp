// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyConvertAnnotationsCommandlet.h"

#include "Animation/AnimData/AttributeIdentifier.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "Animation/AttributeCurve.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "HAL/FileManager.h"
#include "ISourceControlModule.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "RelativeBodyAnnotation.h"
#include "RelativeBodyAnnotationWriter.h"
#include "SourceControlHelpers.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RelativeBodyConvertAnnotationsCommandlet)

#define LOCTEXT_NAMESPACE "RelativeBodyConvertAnnotationsCommandlet"

DEFINE_LOG_CATEGORY_STATIC(LogRelativeBodyConvert, Log, All);

namespace UE::RelativeBody::Private
{
	/** The sequences named by -Sequences= and every sequence under the -Paths= folders */
	static TArray<FSoftObjectPath> GatherSequences(const FString& Params)
	{
		TArray<FSoftObjectPath> Sequences;
		FString List;
		if (FParse::Value(*Params, TEXT("Sequences="), List, /*bShouldStopOnSeparator*/ false))
		{
			TArray<FString> Paths;
			List.ParseIntoArray(Paths, TEXT(","));
			for (FString& Path : Paths)
			{
				Path.TrimStartAndEndInline();
				// A package name stands for the sequence of the same name in it
				if (!Path.Contains(TEXT(".")))
				{
					Path += TEXT(".") + FPackageName::GetShortName(Path);
				}
				Sequences.AddUnique(FSoftObjectPath(Path));
			}
		}
		if (FParse::Value(*Params, TEXT("Paths="), List, /*bShouldStopOnSeparator*/ false))
		{
			TArray<FString> Folders;
			List.ParseIntoArray(Folders, TEXT(","));
			FARFilter Filter;
			Filter.ClassPaths.Add(UAnimSequence::StaticClass()->GetClassPathName());
			Filter.bRecursiveClasses = true;
			Filter.bRecursivePaths = true;
			for (FString& Folder : Folders)
			{
				Folder.TrimStartAndEndInline();
				while (Folder.Len() > 1 && Folder.EndsWith(TEXT("/")))
				{
					Folder.LeftChopInline(1);
				}
				Filter.PackagePaths.Add(*Folder);
			}

			IAssetRegistry& AssetRegistry = FAssetRegistryModule::GetRegistry();
			AssetRegistry.ScanPathsSynchronous(Folders);
			TArray<FAssetData> Assets;
			AssetRegistry.GetAssets(Filter, Assets);
			for (const FAssetData& Asset : Assets)
			{
				Sequences.AddUnique(Asset.GetSoftObjectPath());
			}
		}
		return Sequences;
	}

	/**
	 * Reads the annotation attributes as cooking bakes them, the model's keys minus redundant ones, so the converted data samples the same. The bake put them
	 * on the root bone of the mesh it was configured with, so they are found by name and type on whatever bone that was. False when the sequence has none.
	 */
	static bool ReadAnnotationAttributes(UAnimSequence& Sequence, FRelativeBodyAnnotation& OutAnnotation, FName& OutRootBoneName, FAnimationAttributeIdentifier& OutGraphId, FAnimationAttributeIdentifier& OutFrameId)
	{
		const IAnimationDataModel* Model = Sequence.GetDataModel();
		if (!Model)
		{
			UE_LOGF(LogRelativeBodyConvert, Warning, "%ls has no data model, so its attributes cannot be read", *Sequence.GetPathName());
			return false;
		}

		const FAnimatedBoneAttribute* GraphAttribute = nullptr;
		const FAnimatedBoneAttribute* FrameAttribute = nullptr;
		for (const FAnimatedBoneAttribute& Attribute : Model->GetAttributes())
		{
			if (Attribute.Identifier.GetName() == FRelativeBodyGraphData::GetAttributeName() && Attribute.Identifier.GetType() == FRelativeBodyGraphData::StaticStruct())
			{
				GraphAttribute = &Attribute;
			}
			else if (Attribute.Identifier.GetName() == FRelativeBodyFrameData::GetAttributeName() && Attribute.Identifier.GetType() == FRelativeBodyFrameData::StaticStruct())
			{
				FrameAttribute = &Attribute;
			}
		}
		if (!GraphAttribute || !FrameAttribute)
		{
			if (GraphAttribute || FrameAttribute)
			{
				UE_LOGF(LogRelativeBodyConvert, Warning, "%ls has only one of the two Relative IK annotation attributes; nothing converted", *Sequence.GetPathName());
			}
			return false;
		}
		if (GraphAttribute->Identifier.GetBoneName() != FrameAttribute->Identifier.GetBoneName())
		{
			UE_LOGF(LogRelativeBodyConvert, Warning, "%ls has its Relative IK annotation attributes on different bones; nothing converted", *Sequence.GetPathName());
			return false;
		}

		OutRootBoneName = GraphAttribute->Identifier.GetBoneName();
		OutGraphId = GraphAttribute->Identifier;
		OutFrameId = FrameAttribute->Identifier;
		OutAnnotation.Graph = GraphAttribute->Curve.Evaluate<FRelativeBodyGraphData>(0.f);
		FAttributeCurve FrameCurve = FrameAttribute->Curve;
		FrameCurve.RemoveRedundantKeys();
		for (const FAttributeKey& Key : FrameCurve.GetConstRefOfKeys())
		{
			OutAnnotation.SampleTimes.Add(Key.Time);
			OutAnnotation.SamplePairPoints.Append(Key.GetValue<FRelativeBodyFrameData>().LocalPairPts);
		}
		return true;
	}

	static bool SavePackage(UPackage& Package, UObject& Asset)
	{
		const FString Filename = FPackageName::LongPackageNameToFilename(Package.GetName(), FPackageName::GetAssetPackageExtension());
		const bool bSourceControl = ISourceControlModule::Get().IsEnabled();
		const bool bNewFile = !IFileManager::Get().FileExists(*Filename);
		// A file on disk must be checked out to be writable; a new one can only be marked for add once it exists
		if (bSourceControl && !bNewFile && !USourceControlHelpers::CheckOutFile(Filename, /*bSilent*/ true))
		{
			UE_LOGF(LogRelativeBodyConvert, Error, "Could not check out %ls", *Filename);
			return false;
		}

		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		if (!UPackage::SavePackage(&Package, &Asset, *Filename, Args))
		{
			return false;
		}

		if (bSourceControl && bNewFile && !USourceControlHelpers::MarkFileForAdd(Filename, /*bSilent*/ true))
		{
			UE_LOGF(LogRelativeBodyConvert, Error, "Could not mark %ls for add", *Filename);
			return false;
		}
		return true;
	}
}

int32 URelativeBodyConvertAnnotationsCommandlet::Main(const FString& Params)
{
	using namespace UE::RelativeBody::Private;

	const bool bKeepOldAttributes = FParse::Param(*Params, TEXT("KeepOldAttributes"));
	const TArray<FSoftObjectPath> Sequences = GatherSequences(Params);
	if (Sequences.IsEmpty())
	{
		UE_LOGF(LogRelativeBodyConvert, Error, "Nothing to convert: pass -Sequences=<object paths> and/or -Paths=<folders>");
		return 1;
	}

	int32 NumConverted = 0;
	int32 NumSkipped = 0;
	int32 NumFailed = 0;
	for (int32 Index = 0; Index < Sequences.Num(); ++Index)
	{
		// Nothing holds the sequences of earlier iterations, so a long sweep lets them go
		if (Index > 0 && Index % 32 == 0)
		{
			CollectGarbage(RF_NoFlags);
		}

		const FString SequencePath = Sequences[Index].ToString();
		UAnimSequence* Sequence = LoadObject<UAnimSequence>(nullptr, *SequencePath);
		if (!Sequence)
		{
			UE_LOGF(LogRelativeBodyConvert, Error, "%ls could not be loaded as an animation sequence", *SequencePath);
			++NumFailed;
			continue;
		}

		FRelativeBodyAnnotation Annotation;
		FName RootBoneName;
		FAnimationAttributeIdentifier GraphId;
		FAnimationAttributeIdentifier FrameId;
		if (!ReadAnnotationAttributes(*Sequence, Annotation, RootBoneName, GraphId, FrameId))
		{
			UE_LOGF(LogRelativeBodyConvert, Verbose, "%ls has no Relative IK annotation attributes", *SequencePath);
			++NumSkipped;
			continue;
		}

		const int32 NumSamples = Annotation.SampleTimes.Num();
		URelativeBodyAnnotationData* Data = nullptr;
		{
			IAnimationDataController::FScopedBracket Bracket(Sequence->GetController(), LOCTEXT("Convert", "Convert Relative IK annotation attributes"));
			FAnimationAttributeIdentifier RefId;
			FText Error;
			Data = UE::RelativeBody::WriteAnnotation(*Sequence, MoveTemp(Annotation), RootBoneName, nullptr, RefId, Error);
			if (!Data)
			{
				UE_LOGF(LogRelativeBodyConvert, Error, "Cannot convert %ls: %ls", *SequencePath, *Error.ToString());
				++NumFailed;
				continue;
			}
			if (!bKeepOldAttributes)
			{
				Sequence->GetController().RemoveAttribute(GraphId);
				Sequence->GetController().RemoveAttribute(FrameId);
			}
		}

		if (!SavePackage(*Data->GetPackage(), *Data) || !SavePackage(*Sequence->GetPackage(), *Sequence))
		{
			UE_LOGF(LogRelativeBodyConvert, Error, "Failed to save the conversion of %ls", *SequencePath);
			++NumFailed;
			continue;
		}
		UE_LOGF(LogRelativeBodyConvert, Display, "Converted %ls: %d samples", *SequencePath, NumSamples);
		++NumConverted;
	}

	UE_LOGF(LogRelativeBodyConvert, Display, "%d converted, %d without annotation attributes, %d failed", NumConverted, NumSkipped, NumFailed);
	return NumFailed == 0 ? 0 : 1;
}

#undef LOCTEXT_NAMESPACE
