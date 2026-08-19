// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "WorkspaceNavigation.generated.h"

// Base payload for a workspace navigation; document handlers extend it with their own focus context.
USTRUCT()
struct FWorkspaceNavigationRequest
{
	GENERATED_BODY()

	UPROPERTY()
	TWeakObjectPtr<UObject> NavigationObject;

	// Optional details row to focus, as a property-name chain which is matched against the tail of each row's path
	UPROPERTY()
	TArray<FName> DetailsPropertyPath;

	// InPropertyPath is a '.'-separated property-name chain, e.g. "Struct.SubProp".
	void SetDetailsPropertyPath(const FString& InPropertyPath)
	{
		TArray<FString> Segments;
		InPropertyPath.ParseIntoArray(Segments, TEXT("."));

		DetailsPropertyPath.Reset(Segments.Num());
		for (const FString& Segment : Segments)
		{
			DetailsPropertyPath.Emplace(*Segment);
		}
	}

	// Selects the target and focuses the given property path in its details panel; the shared default for binding sites.
	static TInstancedStruct<FWorkspaceNavigationRequest> MakeForDetails(const UObject* InTarget, const FString& InPropertyPath)
	{
		FWorkspaceNavigationRequest Request;
		Request.NavigationObject = const_cast<UObject*>(InTarget);
		Request.SetDetailsPropertyPath(InPropertyPath);
		return TInstancedStruct<FWorkspaceNavigationRequest>::Make(Request);
	}
};
