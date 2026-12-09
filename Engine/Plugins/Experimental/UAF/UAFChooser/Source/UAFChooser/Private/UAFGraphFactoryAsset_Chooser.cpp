// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "UAFGraphFactoryAsset_Chooser.h"

#include "UAFAnimChooser.h"
#include "UAFChooserCustomVersion.h"

void FUAFGraphFactoryAsset_Chooser::GetObjectReferences(TArray<const UObject*>& OutReferencedObjects) const
{
	OutReferencedObjects.Add(ChooserTable);
}

EUAFChooserEvaluationFrequency FUAFGraphFactoryAsset_Chooser::GetResolvedEvaluationFrequency() const
{
	return UUAFAnimChooserTable::ResolveEvaluationFrequency(EvaluationFrequencyMode, ChooserTable);
}

bool FUAFGraphFactoryAsset_Chooser::Serialize(FArchive& Ar)
{
	// Data saved before the custom version omits EvaluationFrequency when it holds OnBecomeRelevant.
	// That data reads the same as new data left on Auto, so the version tells them apart.
	UE::UAF::Chooser::Private::UseChooserCustomVersion(Ar);

#if WITH_EDITORONLY_DATA
	UE::UAF::Chooser::Private::PreLoadEvaluationFrequency(Ar, EvaluationFrequencyMode, EvaluationFrequency_DEPRECATED);
#endif

	// Returning false falls back to tagged property serialization.
	return false;
}

void FUAFGraphFactoryAsset_Chooser::PostSerialize(const FArchive& Ar)
{
#if WITH_EDITORONLY_DATA
	UE::UAF::Chooser::Private::PostLoadEvaluationFrequency(Ar, EvaluationFrequency_DEPRECATED, EvaluationFrequencyMode);
#endif
}

bool FUAFGraphFactoryAsset_Chooser::ImportTextItem(const TCHAR*& Buffer, int32 PortFlags, UObject* Parent, FOutputDevice* ErrorText)
{
#if WITH_EDITORONLY_DATA
	UE::UAF::Chooser::Private::ImportStructTextWithLegacyEvaluationFrequency(*StaticStruct(), this, Buffer, PortFlags, Parent, ErrorText,
		EvaluationFrequencyMode, EvaluationFrequency_DEPRECATED);
#else
	UE::UAF::Chooser::Private::ImportStructText(*StaticStruct(), this, Buffer, PortFlags, Parent, ErrorText);
#endif

	// A handled native import returns true, and a null Buffer reports failure without a second reflection import.
	return true;
}
