// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

class UAnimSequence;
class URelativeBodyAnnotationData;
struct FAnimationAttributeIdentifier;
struct FRelativeBodyAnnotation;

namespace UE::RelativeBody
{
	/**
	 * Writes Annotation to Sequence's annotation asset, links the asset from the sequence and bakes the two-key FRelativeBodyAnnotationRef attribute on
	 * RootBoneName that names it. The asset is PreferredAsset when given, else the one the sequence already links (wherever it was moved to), else
	 * "<Sequence>_RelIK" next to the sequence, created if needed; an asset another sequence baked is never reused, so a duplicated sequence gets its own.
	 * Both packages are left dirty. Null with OutError set when the annotation is inconsistent or no asset can take it.
	 */
	URelativeBodyAnnotationData* WriteAnnotation(UAnimSequence& Sequence, FRelativeBodyAnnotation&& Annotation, FName RootBoneName, URelativeBodyAnnotationData* PreferredAsset, FAnimationAttributeIdentifier& OutRefAttributeId, FText& OutError);
}
