// Copyright Epic Games, Inc. All Rights Reserved.

#include "UnrealCanvasSpatialAnnotationActorDetails.h"
#include "DetailLayoutBuilder.h"
#include "GameFramework/Actor.h"
#include "UnrealCanvasSpatialAnnotationActor.h"

TSharedRef<IDetailCustomization> FUnrealCanvasSpatialAnnotationActorDetails::MakeInstance()
{
	return MakeShared<FUnrealCanvasSpatialAnnotationActorDetails>();
}

void FUnrealCanvasSpatialAnnotationActorDetails::CustomizeDetails(IDetailLayoutBuilder& DetailBuilder)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailBuilder.GetObjectsBeingCustomized(Objects);
	AActor* Actor = (Objects.Num() == 1) ? Cast<AActor>(Objects[0].Get()) : nullptr;

	if (Actor && Actor->IsA(AUnrealCanvasSpatialAnnotationActor::StaticClass()))
	{
		static const TSet<FName> KeepCategories = {
			FName(TEXT("TransformCommon")),
			FName(TEXT("Transform")),
			FName(TEXT("Unreal Canvas Annotation")),
			FName(TEXT("UnrealCanvasAnnotation")),
		};
		TArray<FName> CategoryNames;
		DetailBuilder.GetCategoryNames(CategoryNames);
		for (const FName& Category : CategoryNames)
		{
			if (!KeepCategories.Contains(Category))
			{
				DetailBuilder.HideCategory(Category);
			}
		}
	}
}
