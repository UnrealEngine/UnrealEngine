// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyAnnotationWriter.h"

#include "Animation/AnimData/AttributeIdentifier.h"
#include "Animation/AnimData/IAnimationDataController.h"
#include "Animation/AnimData/IAnimationDataModel.h"
#include "Animation/AnimSequence.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "RelativeBodyAnnotation.h"
#include "UObject/Package.h"

#define LOCTEXT_NAMESPACE "RelativeBodyAnnotationWriter"

namespace UE::RelativeBody
{
	namespace Private
	{
		/** Whether Sequence may bake into Candidate: it is not yet anyone's, or it is already this sequence's (through a rename as well) */
		static bool CanClaim(const URelativeBodyAnnotationData& Candidate, const UAnimSequence& Sequence)
		{
			return Candidate.SourceSequence.IsNull() || Candidate.SourceSequence.LoadSynchronous() == &Sequence;
		}

		static URelativeBodyAnnotationData* FindOrCreateAnnotationAsset(UAnimSequence& Sequence, URelativeBodyAnnotationData* PreferredAsset, FText& OutError)
		{
			if (PreferredAsset)
			{
				if (!CanClaim(*PreferredAsset, Sequence))
				{
					OutError = LOCTEXT("PreferredAssetTaken", "the chosen annotation asset belongs to another sequence");
					return nullptr;
				}
				return PreferredAsset;
			}

			// A re-bake writes to the asset the sequence links, wherever it has been moved to. A duplicated sequence inherits its source's link and must not
			// write into the source's asset
			if (const URelativeBodyAnnotationUserData* UserData = Sequence.GetAssetUserData<URelativeBodyAnnotationUserData>())
			{
				URelativeBodyAnnotationData* Linked = UserData->Annotation;
				if (Linked && CanClaim(*Linked, Sequence))
				{
					return Linked;
				}
			}

			const FString PackageName = Sequence.GetPackage()->GetName() + TEXT("_RelIK");
			UPackage* Package = CreatePackage(*PackageName);
			// A package already on disk loads first, so saving it does not write its old annotation back
			Package->FullyLoad();

			const FString AssetName = FPackageName::GetShortName(PackageName);
			if (UObject* Existing = FindObject<UObject>(Package, *AssetName))
			{
				URelativeBodyAnnotationData* ExistingData = Cast<URelativeBodyAnnotationData>(Existing);
				if (!ExistingData || !CanClaim(*ExistingData, Sequence))
				{
					OutError = LOCTEXT("SiblingNameTaken", "another asset has the annotation asset's name");
					return nullptr;
				}
				return ExistingData;
			}
			URelativeBodyAnnotationData* Data = NewObject<URelativeBodyAnnotationData>(Package, *AssetName, RF_Public | RF_Standalone | RF_Transactional);
			FAssetRegistryModule::AssetCreated(Data);
			return Data;
		}
	}

	URelativeBodyAnnotationData* WriteAnnotation(UAnimSequence& Sequence, FRelativeBodyAnnotation&& Annotation, FName RootBoneName, URelativeBodyAnnotationData* PreferredAsset, FAnimationAttributeIdentifier& OutRefAttributeId, FText& OutError)
	{
		if (!Annotation.IsValid())
		{
			OutError = LOCTEXT("InvalidAnnotation", "the graph and samples do not match");
			return nullptr;
		}
		URelativeBodyAnnotationData* Data = Private::FindOrCreateAnnotationAsset(Sequence, PreferredAsset, OutError);
		if (!Data)
		{
			return nullptr;
		}

		// Held poses cost no samples, as they cost no keys in the cooked attribute curves this replaces
		Annotation.RemoveRedundantSamples();

		Data->Modify();
		Data->Annotation = MoveTemp(Annotation);
		Data->SourceSequence = &Sequence;
		// The cook strips the samples by the sequence's rules, which the asset cannot reach from its own package. The key count gate is the one the
		// sequence applies to all its attribute curves
		Data->FrameStrippingSettings = Sequence.VariableFrameStrippingSettings;
		Data->bAllowFrameStripping = Sequence.bAllowFrameStripping && Sequence.GetNumberOfSampledKeys() > 10;

		Sequence.Modify();
		URelativeBodyAnnotationUserData* UserData = Sequence.GetAssetUserData<URelativeBodyAnnotationUserData>();
		if (!UserData)
		{
			UserData = NewObject<URelativeBodyAnnotationUserData>(&Sequence, NAME_None, RF_Transactional);
			Sequence.AddAssetUserData(UserData);
		}
		UserData->Modify();
		UserData->Annotation = Data;

		// Two keys spanning the sequence, so the attribute evaluates to the sequence time in the asset's samples
		FRelativeBodyAnnotationRef Start;
		Start.Annotation = FTopLevelAssetPath(Data);
		FRelativeBodyAnnotationRef End = Start;
		End.Time = Sequence.GetPlayLength();
		const float KeyTimes[] = { Start.Time, End.Time };
		const FRelativeBodyAnnotationRef KeyValues[] = { Start, End };

		OutRefAttributeId = UAnimationAttributeIdentifierExtensions::CreateAttributeIdentifier(
			&Sequence, FRelativeBodyAnnotationRef::GetAttributeName(), RootBoneName, FRelativeBodyAnnotationRef::StaticStruct());
		IAnimationDataController& Controller = Sequence.GetController();
		if (!Sequence.GetDataModel()->FindAttribute(OutRefAttributeId))
		{
			Controller.AddAttribute(OutRefAttributeId);
		}
		Controller.SetTypedAttributeKeys<FRelativeBodyAnnotationRef>(OutRefAttributeId, KeyTimes, KeyValues);
		return Data;
	}
}

#undef LOCTEXT_NAMESPACE
