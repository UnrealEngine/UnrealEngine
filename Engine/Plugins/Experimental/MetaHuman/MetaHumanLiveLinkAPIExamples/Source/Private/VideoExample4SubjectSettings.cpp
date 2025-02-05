// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample4SubjectSettings.h"
#include "VideoExample4Subject.h"



#if WITH_EDITOR
void UVideoExample4SubjectSettings::PostEditChangeProperty(struct FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	if (FProperty* Property = InPropertyChangedEvent.Property)
	{
		const FName PropertyName = *Property->GetName();

		const bool bColourChanged = PropertyName == GET_MEMBER_NAME_CHECKED(ThisClass, Colour);

		FVideoExample4Subject* VideoExample4Subject = (FVideoExample4Subject*) Subject;

		if (bColourChanged)
		{
			VideoExample4Subject->SetColour(Colour);
		}
	}
}
#endif
