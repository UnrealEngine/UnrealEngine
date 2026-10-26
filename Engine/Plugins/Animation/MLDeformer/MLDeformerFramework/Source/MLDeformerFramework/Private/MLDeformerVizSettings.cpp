// Copyright Epic Games, Inc. All Rights Reserved.

#include "MLDeformerVizSettings.h"
#include "Animation/AnimSequence.h"

#if WITH_EDITORONLY_DATA
void UMLDeformerVizSettings::SetTestAnimSequence(UAnimSequence* InAnim)  		{ TestAnimSequence = InAnim; }

const UAnimSequence* UMLDeformerVizSettings::GetTestAnimSequence() const		{ return TestAnimSequence.LoadSynchronous(); }

UAnimSequence* UMLDeformerVizSettings::GetTestAnimSequence()					{ return TestAnimSequence.LoadSynchronous(); }
#endif
