// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "Math/Transform.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class USkeletalMesh;
class USkeletalMeshComponent;
class USkeleton;
struct FAnimGenOfflineComponentLocator;

namespace UE::AnimGenOffline
{
	/** Animation target and compatibility identity relative to an actor, shared by authoring and playback. */
	struct ANIMGENOFFLINERUNTIME_API FAnimGenOfflineResolvedCharacter
	{
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<USkeletalMeshComponent> MainMesh;
		TWeakObjectPtr<USkeletalMesh> Mesh;
		TWeakObjectPtr<USkeleton> Skeleton;
		FTransform ComponentToActor = FTransform::Identity;
		FString Identity;

		static void InitializeSignatureCache();
		static void ResetSignatureCache();

		static bool Inspect(AActor& Actor, const FAnimGenOfflineComponentLocator& Locator, FAnimGenOfflineResolvedCharacter& OutContext, FText& OutError);
		static bool IsSupportedFrame(const FTransform& Transform);
	};
}
