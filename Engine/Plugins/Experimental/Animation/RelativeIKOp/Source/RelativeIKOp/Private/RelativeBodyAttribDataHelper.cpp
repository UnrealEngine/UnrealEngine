// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RelativeBodyAttribDataHelper.h"

#include "Animation/AnimSequence.h"
#include "Animation/AttributesContainer.h"
#include "Animation/AttributesRuntime.h"
#include "Components/SkeletalMeshComponent.h"

namespace UE::RelativeBody::Private
{
	/** Copies a valid annotation's graph and its frame at Time */
	static bool CopyAnnotation(const FRelativeBodyAnnotation& Annotation, float Time, FRelativeBodyGraphData& OutGraphData, FRelativeBodyFrameData& OutFrameData)
	{
		OutGraphData = Annotation.Graph;
		return Annotation.SampleFrame(Time, OutFrameData);
	}
}

bool FRelativeBodyAttribDataLoader::LoadAttribData(FRelativeBodyGraphData& OutGraphData, FRelativeBodyFrameData& OutFrameData, int32 RootBoneIndex, const USkeletalMeshComponent& SourceMeshComponent, FRelativeBodyAnnotationCache& InOutCache)
{
	const UE::Anim::FAttributeId RefId(FRelativeBodyAnnotationRef::GetAttributeName(), RootBoneIndex, UE::Anim::BoneAttributeNamespace);
	const FRelativeBodyAnnotationRef* Ref = SourceMeshComponent.GetCustomAttributes().Find<FRelativeBodyAnnotationRef>(RefId);
	if (!Ref)
	{
		return false;
	}

	// The asset loads with its sequence, so it is only looked up when the pose names another one, or the one it named was destroyed. An asset that is not
	// loaded at that lookup stays unresolved until the pose names another
	if (Ref->Annotation != InOutCache.Path || InOutCache.Annotation.IsStale())
	{
		InOutCache.Path = Ref->Annotation;
		// Validated once here rather than every frame; an inconsistent asset is treated as absent
		const URelativeBodyAnnotationData* Found = FindObject<URelativeBodyAnnotationData>(Ref->Annotation);
		InOutCache.Annotation = (Found && Found->Annotation.IsValid()) ? Found : nullptr;
	}
	const URelativeBodyAnnotationData* Data = InOutCache.Annotation.Get();
	return Data && UE::RelativeBody::Private::CopyAnnotation(Data->Annotation, Ref->Time, OutGraphData, OutFrameData);
}

#if WITH_EDITOR

bool FRelativeBodyAttribDataLoader::LoadAttribDataFromSequence(FRelativeBodyGraphData& OutGraphData, FRelativeBodyFrameData& OutFrameData, int32 RootBoneIndex, UAnimSequence* Sequence, float FrameTime)
{
	const URelativeBodyAnnotationUserData* UserData = Sequence ? Sequence->GetAssetUserData<URelativeBodyAnnotationUserData>() : nullptr;
	const URelativeBodyAnnotationData* Data = UserData ? UserData->Annotation.Get() : nullptr;
	return Data && Data->Annotation.IsValid() && UE::RelativeBody::Private::CopyAnnotation(Data->Annotation, FrameTime, OutGraphData, OutFrameData);
}

#endif // WITH_EDITOR
