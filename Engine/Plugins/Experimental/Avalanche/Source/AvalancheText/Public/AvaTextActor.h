// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AvaText3DComponent.h"
#include "GameFramework/Actor.h"
#include "AvaTextActor.generated.h"

class UText3DCharacterTransform;
struct FAvaColorChangeData;

UCLASS(MinimalAPI, ClassGroup = (Text3D), DisplayName = "Motion Design Text", meta = (ComponentWrapperClass))
class AAvaTextActor : public AActor
{
	GENERATED_BODY()

public:
	AAvaTextActor();

	UText3DComponent* GetText3DComponent() const
	{
		return Text3DComponent;
	}

	AVALANCHETEXT_API FAvaColorChangeData GetColorData() const;
	AVALANCHETEXT_API void SetColorData(const FAvaColorChangeData& InColorData);

private:
	UPROPERTY(Category = "Text", VisibleAnywhere, BlueprintReadOnly, meta = (AllowPrivateAccess = "true"))
	TObjectPtr<UText3DComponent> Text3DComponent;

	UE_DEPRECATED(5.6, "Use Transform Extension instead")
	UPROPERTY()
	TObjectPtr<UText3DCharacterTransform> Text3DCharacterTransform;
};
